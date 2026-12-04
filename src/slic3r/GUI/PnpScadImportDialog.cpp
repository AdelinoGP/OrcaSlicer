#include "slic3r/GUI/PnpScadImportDialog.hpp"

#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/PnpBackend.hpp"
#include "slic3r/GUI/Widgets/ProgressDialog.hpp"
#include "libslic3r/Utils.hpp"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/listctrl.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>

namespace fs = boost::filesystem;

namespace Slic3r {
namespace GUI {

namespace {

std::string format_double_c(double v)
{
    if (!std::isfinite(v))
        return "0";
    if (v == 0.0)
        return "0";
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::setprecision(12) << v;
    return oss.str();
}

bool parse_double_c(const std::string& s, double& out)
{
    std::string trimmed = s;
    auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!trimmed.empty() && is_ws(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && is_ws(static_cast<unsigned char>(trimmed.back())))  trimmed.pop_back();
    if (trimmed.empty())
        return false;
    std::replace(trimmed.begin(), trimmed.end(), ',', '.');
    std::istringstream iss(trimmed);
    iss.imbue(std::locale::classic());
    double val = 0.0;
    iss >> val;
    if (!iss || !iss.eof() || !std::isfinite(val))
        return false;
    out = val;
    return true;
}

std::string escape_scad_string(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size() + 2);
    out.push_back('"');
    for (unsigned char c : raw) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:   out.push_back(static_cast<char>(c)); break;
        }
    }
    out.push_back('"');
    return out;
}

bool unescape_scad_string_literal(const std::string& expr, std::string& out)
{
    std::string s = expr;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))   s.pop_back();
    if (s.size() < 2 || s.front() != '"' || s.back() != '"')
        return false;
    out.clear();
    for (size_t i = 1; i + 1 < s.size(); ++i) {
        if (s[i] == '\\' && i + 2 < s.size()) {
            ++i;
            switch (s[i]) {
            case '\\': out.push_back('\\'); break;
            case '"':  out.push_back('"');  break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            default:   out.push_back(s[i]); break;
            }
        } else {
            out.push_back(s[i]);
        }
    }
    return true;
}

bool parse_bool_literal(const std::string& expr, bool& out)
{
    std::string s = expr;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))   s.pop_back();
    if (s == "true")  { out = true;  return true; }
    if (s == "false") { out = false; return true; }
    return false;
}

std::string read_utf8_file_best_effort(const fs::path& p)
{
    boost::nowide::ifstream ifs(p.string(), std::ios::binary);
    if (!ifs)
        return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

} // namespace

ScadLineCol scad_byte_offset_to_line_col(const std::string& utf8_src, size_t byte_offset)
{
    const size_t clamped = std::min(byte_offset, utf8_src.size());
    size_t line = 1;
    size_t col  = 1;
    for (size_t i = 0; i < clamped; ++i) {
        const unsigned char b = static_cast<unsigned char>(utf8_src[i]);
        if (b == '\n') {
            ++line;
            col = 1;
        } else if (b == '\r') {
            // Ignore CR before LF; treat lone CR as newline only if not followed by LF.
            if (i + 1 >= utf8_src.size() || utf8_src[i + 1] != '\n') {
                ++line;
                col = 1;
            }
        } else if ((b & 0xC0u) != 0x80u) {
            // Count UTF-8 codepoint lead bytes (skip continuation bytes 10xxxxxx).
            ++col;
        }
    }
    return {line, col};
}

std::string scad_format_diagnostics(
    const std::string&                    utf8_src,
    const std::vector<PnpScadDiagnostic>& diagnostics,
    const std::optional<PnpScadError>&    error)
{
    std::ostringstream oss;
    if (error) {
        oss << "[" << (!error->code.empty() ? error->code : error->kind) << "] ";
        if (error->parameter && !error->parameter->empty())
            oss << "(param " << *error->parameter << ") ";
        oss << error->message;
    }
    for (const PnpScadDiagnostic& d : diagnostics) {
        if (oss.tellp() > 0)
            oss << "\n";
        oss << "[";
        if (!d.diag_class.empty())
            oss << d.diag_class;
        else if (!d.stage.empty())
            oss << d.stage;
        else
            oss << "diag";
        if (!d.code.empty())
            oss << "/" << d.code;
        oss << "]";
        if (d.span) {
            const ScadLineCol s = scad_byte_offset_to_line_col(utf8_src, d.span->start);
            const ScadLineCol e = scad_byte_offset_to_line_col(utf8_src, d.span->end);
            oss << " line " << s.line << ":" << s.col;
            if (e.line != s.line || e.col != s.col)
                oss << "-" << e.line << ":" << e.col;
        }
        oss << ": " << d.message;
    }
    return oss.str();
}

std::string scad_param_value_to_expr(const PnpScadParamValue& value)
{
    switch (value.type) {
    case PnpScadParamValue::Type::Number:
        return format_double_c(value.number_val);
    case PnpScadParamValue::Type::Bool:
        return value.bool_val ? "true" : "false";
    case PnpScadParamValue::Type::Text:
        return escape_scad_string(value.text_val);
    case PnpScadParamValue::Type::Vector: {
        std::string out = "[";
        for (size_t i = 0; i < value.vector_val.size(); ++i) {
            if (i > 0) out += ", ";
            out += format_double_c(value.vector_val[i]);
        }
        out.push_back(']');
        return out;
    }
    }
    return "0";
}

fs::path scad_make_temp_stl_path(const std::string& prefix)
{
    static std::atomic<uint64_t> counter{0};
    const uint64_t seq = ++counter;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string name = prefix + "_" + std::to_string(now) + "_" + std::to_string(seq) + ".stl";
    return fs::temp_directory_path() / name;
}

// ---------------------------------------------------------------------------
// ScadCustomizerPanel
// ---------------------------------------------------------------------------

ScadCustomizerPanel::ScadCustomizerPanel(wxWindow* parent,
                                         bool      show_raw_overrides,
                                         bool      show_mesh_settings)
    : wxPanel(parent, wxID_ANY)
    , m_show_raw_overrides(show_raw_overrides)
    , m_show_mesh_settings(show_mesh_settings)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_THEME);
    m_scroll->SetScrollRate(0, 12);
    root->Add(m_scroll, 1, wxEXPAND | wxALL, 4);

    // 2D Extrude Height row + warning banner (highlighted when SCAD_NEEDS_EXTRUSION fires).
    m_extrude_banner = new wxStaticText(
        this, wxID_ANY,
        _L("This script produces 2D geometry. Enter an Extrude Height (mm) above 0 to extrude it into a 3D solid."));
    m_extrude_banner->SetForegroundColour(wxColour(210, 110, 0));
    m_extrude_banner->Wrap(420);
    m_extrude_banner->Hide();
    root->Add(m_extrude_banner, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);

    auto* extrude_row = new wxBoxSizer(wxHORIZONTAL);
    auto* extrude_lbl = new wxStaticText(this, wxID_ANY, _L("2D Extrude Height (mm):"));
    extrude_lbl->SetToolTip(_L("Optional height in mm for 2D OpenSCAD scripts (leave empty or 0 for 3D scripts)."));
    m_extrude_height = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(90, -1));
    m_extrude_height->SetHint(_L("auto (3D)"));
    m_extrude_height->SetToolTip(extrude_lbl->GetToolTipText());
    extrude_row->Add(extrude_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    extrude_row->Add(m_extrude_height, 0, wxALIGN_CENTER_VERTICAL);

    if (m_show_mesh_settings) {
        extrude_row->AddSpacer(14);
        auto* tol_lbl = new wxStaticText(this, wxID_ANY, _L("Mesh tol (mm):"));
        m_mesh_tolerance = new wxTextCtrl(this, wxID_ANY, "0.01", wxDefaultPosition, wxSize(60, -1));
        m_mesh_tolerance->SetToolTip(_L("Vertex deduplication tolerance for Mesh -> B-rep conversion."));
        auto* ang_lbl = new wxStaticText(this, wxID_ANY, _L("Merge angle (°):"));
        m_mesh_merge_angle = new wxTextCtrl(this, wxID_ANY, "5.0", wxDefaultPosition, wxSize(55, -1));
        m_mesh_merge_angle->SetToolTip(_L("Coplanar face merge threshold in degrees (0 disables merging)."));
        extrude_row->Add(tol_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        extrude_row->Add(m_mesh_tolerance, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
        extrude_row->Add(ang_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        extrude_row->Add(m_mesh_merge_angle, 0, wxALIGN_CENTER_VERTICAL);
    }
    root->Add(extrude_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 6);

    if (m_show_raw_overrides) {
        auto* raw_box = new wxStaticBoxSizer(wxVERTICAL, this, _L("Raw Overrides (NAME = EXPR)"));
        m_raw_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 88),
                                    wxLC_REPORT | wxLC_SINGLE_SEL | wxBORDER_SIMPLE);
        m_raw_list->InsertColumn(0, _L("Name"), wxLIST_FORMAT_LEFT, 140);
        m_raw_list->InsertColumn(1, _L("Expression"), wxLIST_FORMAT_LEFT, 240);
        m_raw_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& e) {
            const long idx = e.GetIndex();
            if (idx >= 0) {
                m_raw_name->SetValue(m_raw_list->GetItemText(idx, 0));
                m_raw_expr->SetValue(m_raw_list->GetItemText(idx, 1));
            }
        });
        raw_box->Add(m_raw_list, 1, wxEXPAND | wxALL, 4);

        auto* edit_row = new wxBoxSizer(wxHORIZONTAL);
        m_raw_name = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(120, -1));
        m_raw_name->SetHint(_L("param_name"));
        m_raw_expr = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(150, -1), wxTE_PROCESS_ENTER);
        m_raw_expr->SetHint(_L("expression"));
        m_raw_set_btn    = new wxButton(this, wxID_ANY, _L("Set"), wxDefaultPosition, wxSize(52, -1));
        m_raw_remove_btn = new wxButton(this, wxID_ANY, _L("Remove"), wxDefaultPosition, wxSize(68, -1));
        m_raw_set_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_raw_set(); });
        m_raw_expr->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { on_raw_set(); });
        m_raw_remove_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_raw_remove(); });

        edit_row->Add(m_raw_name, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        edit_row->Add(new wxStaticText(this, wxID_ANY, "="), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        edit_row->Add(m_raw_expr, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        edit_row->Add(m_raw_set_btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        edit_row->Add(m_raw_remove_btn, 0, wxALIGN_CENTER_VERTICAL);
        raw_box->Add(edit_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);

        root->Add(raw_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
    }

    SetSizer(root);
}

void ScadCustomizerPanel::set_schema(const std::vector<PnpScadParamSpec>&     specs,
                                     const std::map<std::string, std::string>& overrides,
                                     double                                    extrude_height_mm,
                                     double                                    mesh_tolerance,
                                     double                                    mesh_merge_angle)
{
    m_scroll->Freeze();
    m_scroll->DestroyChildren();
    m_bindings.clear();
    m_raw_overrides.clear();
    m_empty_label = nullptr;

    if (m_extrude_height) {
        if (extrude_height_mm > 0.0)
            m_extrude_height->ChangeValue(wxString::FromUTF8(format_double_c(extrude_height_mm)));
        else
            m_extrude_height->ChangeValue(wxEmptyString);
    }
    if (m_mesh_tolerance)
        m_mesh_tolerance->ChangeValue(wxString::FromUTF8(format_double_c(mesh_tolerance > 0.0 ? mesh_tolerance : 0.01)));
    if (m_mesh_merge_angle)
        m_mesh_merge_angle->ChangeValue(wxString::FromUTF8(format_double_c(mesh_merge_angle >= 0.0 ? mesh_merge_angle : 5.0)));

    auto* scroll_sizer = new wxBoxSizer(wxVERTICAL);

    // Track which override keys were bound to a Customizer widget vs left for the raw table.
    std::map<std::string, bool> bound_overrides;

    if (specs.empty()) {
        m_empty_label = new wxStaticText(
            m_scroll, wxID_ANY,
            _L("No OpenSCAD Customizer parameters declared in this script.\nUse the Script tab or Raw Overrides below."));
        scroll_sizer->Add(m_empty_label, 0, wxALL, 8);
    } else {
        // Preserve group appearance order while grouping parameters under their section title.
        std::vector<std::string> group_order;
        std::map<std::string, std::vector<const PnpScadParamSpec*>> grouped;
        for (const PnpScadParamSpec& sp : specs) {
            const std::string grp = (sp.group && !sp.group->empty()) ? *sp.group : std::string("Global");
            if (grouped.find(grp) == grouped.end())
                group_order.push_back(grp);
            grouped[grp].push_back(&sp);
        }

        for (const std::string& grp : group_order) {
            auto* box  = new wxStaticBoxSizer(wxVERTICAL, m_scroll, wxString::FromUTF8(grp));
            auto* grid = new wxFlexGridSizer(2, 6, 10);
            grid->AddGrowableCol(1, 1);

            for (const PnpScadParamSpec* sp : grouped[grp]) {
                ParamBinding binding;
                binding.spec         = *sp;
                binding.default_expr = scad_param_value_to_expr(sp->default_value);

                auto ov_it = overrides.find(sp->name);
                const bool has_ov = (ov_it != overrides.end());
                const std::string active_expr = has_ov ? ov_it->second : binding.default_expr;
                binding.initially_overridden  = has_ov;

                auto* name_lbl = new wxStaticText(m_scroll, wxID_ANY, wxString::FromUTF8(sp->name));
                wxString tip;
                if (sp->description && !sp->description->empty())
                    tip = wxString::FromUTF8(*sp->description);
                if (!tip.empty())
                    name_lbl->SetToolTip(tip);
                grid->Add(name_lbl, 0, wxALIGN_CENTER_VERTICAL);

                bool represented = true;
                switch (sp->control.kind) {
                case PnpScadParamControl::Kind::Slider: {
                    double cur = sp->default_value.number_val;
                    if (has_ov && !parse_double_c(active_expr, cur))
                        represented = false;
                    const double lo   = sp->control.min_value;
                    const double hi   = std::max(sp->control.max_value, lo);
                    double       step = sp->control.step_value.value_or(0.0);
                    if (step <= 0.0)
                        step = (hi > lo) ? (hi - lo) / 100.0 : 1.0;
                    int ticks = (hi > lo) ? static_cast<int>(std::llround((hi - lo) / step)) : 1;
                    if (ticks <= 0) ticks = 1;
                    if (ticks > 10000) {
                        ticks = 10000;
                        step  = (hi - lo) / static_cast<double>(ticks);
                    }
                    const double clamped = std::clamp(cur, lo, hi);
                    const int    pos     = std::clamp(static_cast<int>(std::llround((clamped - lo) / step)), 0, ticks);

                    auto* row    = new wxBoxSizer(wxHORIZONTAL);
                    auto* slider = new wxSlider(m_scroll, wxID_ANY, pos, 0, ticks, wxDefaultPosition, wxSize(140, -1));
                    auto* txt    = new wxTextCtrl(m_scroll, wxID_ANY, wxString::FromUTF8(format_double_c(cur)),
                                                  wxDefaultPosition, wxSize(72, -1));
                    if (!tip.empty()) {
                        slider->SetToolTip(tip);
                        txt->SetToolTip(tip);
                    }
                    slider->Bind(wxEVT_SLIDER, [slider, txt, lo, step](wxCommandEvent&) {
                        const double v = lo + static_cast<double>(slider->GetValue()) * step;
                        txt->ChangeValue(wxString::FromUTF8(format_double_c(v)));
                    });
                    txt->Bind(wxEVT_TEXT, [slider, txt, lo, hi, step, ticks](wxCommandEvent& e) {
                        double v = 0.0;
                        if (parse_double_c(std::string(txt->GetValue().ToUTF8().data()), v)) {
                            const int p = std::clamp(static_cast<int>(std::llround((std::clamp(v, lo, hi) - lo) / step)), 0, ticks);
                            slider->SetValue(p);
                        }
                        e.Skip();
                    });
                    row->Add(slider, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
                    row->Add(txt, 0, wxALIGN_CENTER_VERTICAL);
                    grid->Add(row, 1, wxEXPAND);

                    binding.slider      = slider;
                    binding.text        = txt;
                    binding.slider_min  = lo;
                    binding.slider_step = step;
                    break;
                }
                case PnpScadParamControl::Kind::Number: {
                    double cur = sp->default_value.number_val;
                    if (has_ov && !parse_double_c(active_expr, cur))
                        represented = false;
                    auto* spin = new wxSpinCtrlDouble(m_scroll, wxID_ANY, wxEmptyString,
                                                      wxDefaultPosition, wxSize(120, -1),
                                                      wxSP_ARROW_KEYS, -1e6, 1e6, cur, 0.5);
                    spin->SetDigits(3);
                    if (!tip.empty())
                        spin->SetToolTip(tip);
                    grid->Add(spin, 0, wxALIGN_CENTER_VERTICAL);
                    binding.spin = spin;
                    break;
                }
                case PnpScadParamControl::Kind::Checkbox: {
                    bool cur = sp->default_value.bool_val;
                    if (has_ov && !parse_bool_literal(active_expr, cur))
                        represented = false;
                    auto* chk = new wxCheckBox(m_scroll, wxID_ANY, wxEmptyString);
                    chk->SetValue(cur);
                    if (!tip.empty())
                        chk->SetToolTip(tip);
                    grid->Add(chk, 0, wxALIGN_CENTER_VERTICAL);
                    binding.check = chk;
                    break;
                }
                case PnpScadParamControl::Kind::Dropdown: {
                    auto* choice = new wxChoice(m_scroll, wxID_ANY);
                    int   sel    = 0;
                    bool  matched = false;
                    for (size_t ci = 0; ci < sp->control.choices.size(); ++ci) {
                        const auto& ch   = sp->control.choices[ci];
                        const std::string expr = scad_param_value_to_expr(ch.value);
                        binding.choice_exprs.push_back(expr);
                        const std::string lbl = !ch.label.empty() ? ch.label : expr;
                        choice->Append(wxString::FromUTF8(lbl));
                        if (expr == active_expr) {
                            sel     = static_cast<int>(ci);
                            matched = true;
                        }
                    }
                    if (!matched && has_ov)
                        represented = false;
                    if (choice->GetCount() > 0)
                        choice->SetSelection(sel);
                    if (!tip.empty())
                        choice->SetToolTip(tip);
                    grid->Add(choice, 1, wxEXPAND);
                    binding.choice = choice;
                    break;
                }
                case PnpScadParamControl::Kind::Text: {
                    std::string cur = sp->default_value.text_val;
                    if (has_ov && !unescape_scad_string_literal(active_expr, cur))
                        represented = false;
                    auto* txt = new wxTextCtrl(m_scroll, wxID_ANY, wxString::FromUTF8(cur));
                    if (sp->control.max_length && *sp->control.max_length > 0)
                        txt->SetMaxLength(*sp->control.max_length);
                    if (!tip.empty())
                        txt->SetToolTip(tip);
                    grid->Add(txt, 1, wxEXPAND);
                    binding.text = txt;
                    break;
                }
                case PnpScadParamControl::Kind::Vector: {
                    auto* txt = new wxTextCtrl(m_scroll, wxID_ANY, wxString::FromUTF8(active_expr));
                    if (!tip.empty())
                        txt->SetToolTip(tip);
                    grid->Add(txt, 1, wxEXPAND);
                    binding.text = txt;
                    break;
                }
                }

                if (has_ov && represented)
                    bound_overrides[sp->name] = true;
                m_bindings.push_back(std::move(binding));
            }

            box->Add(grid, 0, wxEXPAND | wxALL, 6);
            scroll_sizer->Add(box, 0, wxEXPAND | wxALL, 4);
        }
    }

    // Any override not matched/represented by a typed Customizer control goes to the raw table.
    for (const auto& kv : overrides) {
        if (bound_overrides.find(kv.first) == bound_overrides.end())
            m_raw_overrides[kv.first] = kv.second;
    }

    m_scroll->SetSizer(scroll_sizer);
    m_scroll->FitInside();
    m_scroll->Thaw();
    rebuild_raw_list();
    wxGetApp().UpdateDarkUIWin(m_scroll);
    Layout();
}

std::string ScadCustomizerPanel::read_binding_expr(const ParamBinding& b) const
{
    switch (b.spec.control.kind) {
    case PnpScadParamControl::Kind::Slider:
        if (b.text) {
            double v = 0.0;
            const std::string raw(b.text->GetValue().ToUTF8().data());
            if (parse_double_c(raw, v))
                return format_double_c(v);
            return raw;
        }
        return b.default_expr;
    case PnpScadParamControl::Kind::Number:
        if (b.spin)
            return format_double_c(b.spin->GetValue());
        return b.default_expr;
    case PnpScadParamControl::Kind::Checkbox:
        if (b.check)
            return b.check->GetValue() ? "true" : "false";
        return b.default_expr;
    case PnpScadParamControl::Kind::Dropdown:
        if (b.choice) {
            const int sel = b.choice->GetSelection();
            if (sel >= 0 && sel < static_cast<int>(b.choice_exprs.size()))
                return b.choice_exprs[static_cast<size_t>(sel)];
        }
        return b.default_expr;
    case PnpScadParamControl::Kind::Text:
        if (b.text)
            return escape_scad_string(std::string(b.text->GetValue().ToUTF8().data()));
        return b.default_expr;
    case PnpScadParamControl::Kind::Vector:
        if (b.text)
            return std::string(b.text->GetValue().ToUTF8().data());
        return b.default_expr;
    }
    return b.default_expr;
}

std::map<std::string, std::string> ScadCustomizerPanel::collect_params() const
{
    std::map<std::string, std::string> out;
    for (const ParamBinding& b : m_bindings) {
        const std::string expr = read_binding_expr(b);
        if (expr != b.default_expr)
            out[b.spec.name] = expr;
    }
    // Raw overrides always win for matching keys.
    for (const auto& kv : m_raw_overrides)
        out[kv.first] = kv.second;
    return out;
}

double ScadCustomizerPanel::extrude_height_mm() const
{
    if (!m_extrude_height)
        return 0.0;
    double v = 0.0;
    if (parse_double_c(std::string(m_extrude_height->GetValue().ToUTF8().data()), v) && v > 0.0)
        return v;
    return 0.0;
}

double ScadCustomizerPanel::mesh_tolerance() const
{
    if (!m_mesh_tolerance)
        return 0.01;
    double v = 0.0;
    if (parse_double_c(std::string(m_mesh_tolerance->GetValue().ToUTF8().data()), v) && v > 0.0)
        return v;
    return 0.01;
}

double ScadCustomizerPanel::mesh_merge_angle() const
{
    if (!m_mesh_merge_angle)
        return 5.0;
    double v = 0.0;
    if (parse_double_c(std::string(m_mesh_merge_angle->GetValue().ToUTF8().data()), v) && v >= 0.0)
        return v;
    return 5.0;
}

void ScadCustomizerPanel::highlight_extrude_height(bool highlight)
{
    if (m_extrude_banner)
        m_extrude_banner->Show(highlight);
    if (m_extrude_height) {
        if (highlight) {
            if (wxGetApp().dark_mode()) {
                m_extrude_height->SetBackgroundColour(wxColour(90, 62, 18));
                m_extrude_height->SetForegroundColour(*wxWHITE);
            } else {
                m_extrude_height->SetBackgroundColour(wxColour(255, 240, 200));
                m_extrude_height->SetForegroundColour(*wxBLACK);
            }
            m_extrude_height->SetFocus();
        } else {
            m_extrude_height->SetBackgroundColour(wxNullColour);
            m_extrude_height->SetForegroundColour(wxNullColour);
            wxGetApp().UpdateDarkUIWin(m_extrude_height);
        }
        m_extrude_height->Refresh();
    }
    Layout();
}

void ScadCustomizerPanel::set_controls_enabled(bool enabled)
{
    if (m_scroll)           m_scroll->Enable(enabled);
    if (m_extrude_height)   m_extrude_height->Enable(enabled);
    if (m_mesh_tolerance)   m_mesh_tolerance->Enable(enabled);
    if (m_mesh_merge_angle) m_mesh_merge_angle->Enable(enabled);
    if (m_raw_list)         m_raw_list->Enable(enabled);
    if (m_raw_name)         m_raw_name->Enable(enabled);
    if (m_raw_expr)         m_raw_expr->Enable(enabled);
    if (m_raw_set_btn)      m_raw_set_btn->Enable(enabled);
    if (m_raw_remove_btn)   m_raw_remove_btn->Enable(enabled);
}

void ScadCustomizerPanel::rebuild_raw_list()
{
    if (!m_raw_list)
        return;
    m_raw_list->DeleteAllItems();
    long row = 0;
    for (const auto& kv : m_raw_overrides) {
        m_raw_list->InsertItem(row, wxString::FromUTF8(kv.first));
        m_raw_list->SetItem(row, 1, wxString::FromUTF8(kv.second));
        ++row;
    }
}

void ScadCustomizerPanel::on_raw_set()
{
    if (!m_raw_name || !m_raw_expr)
        return;
    std::string name(m_raw_name->GetValue().ToUTF8().data());
    std::string expr(m_raw_expr->GetValue().ToUTF8().data());
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t'))   name.pop_back();
    if (name.empty())
        return;
    if (expr.empty())
        m_raw_overrides.erase(name);
    else
        m_raw_overrides[name] = expr;
    rebuild_raw_list();
}

void ScadCustomizerPanel::on_raw_remove()
{
    if (!m_raw_list)
        return;
    const long sel = m_raw_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0)
        return;
    const std::string name(m_raw_list->GetItemText(sel, 0).ToUTF8().data());
    m_raw_overrides.erase(name);
    rebuild_raw_list();
}

// ---------------------------------------------------------------------------
// PnpScadImportDialog (Prepare-tab compact modal dialog)
// ---------------------------------------------------------------------------

PnpScadImportDialog::PnpScadImportDialog(wxWindow*                            parent,
                                         const fs::path&                      scad_path,
                                         const std::string&                   source_text,
                                         const std::vector<PnpScadParamSpec>& specs,
                                         const fs::path&                      output_stl_path,
                                         bool                                 needs_extrusion,
                                         const std::string&                   initial_diagnostics)
    : DPIDialog(parent, wxID_ANY, _L("OpenSCAD Import Parameters"),
                wxDefaultPosition, wxSize(520, 520),
                wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_scad_path(scad_path)
    , m_source_text(source_text)
    , m_output_stl_path(output_stl_path)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    auto* top = new wxBoxSizer(wxVERTICAL);

    auto* hdr = new wxStaticText(this, wxID_ANY,
        wxString::Format(_L("Script: %s"), from_path(scad_path.filename())));
    top->Add(hdr, 0, wxEXPAND | wxALL, 8);

    m_customizer = new ScadCustomizerPanel(this, /*show_raw_overrides=*/true, /*show_mesh_settings=*/false);
    m_customizer->set_schema(specs, {}, /*extrude_height_mm=*/0.0);
    top->Add(m_customizer, 1, wxEXPAND | wxLEFT | wxRIGHT, 6);

    m_diagnostics = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(initial_diagnostics),
                                   wxDefaultPosition, wxSize(-1, 84),
                                   wxTE_MULTILINE | wxTE_READONLY | wxHSCROLL);
    wxFont mono(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
    m_diagnostics->SetFont(mono);
    if (initial_diagnostics.empty())
        m_diagnostics->Hide();
    top->Add(m_diagnostics, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

    m_status = new wxStaticText(this, wxID_ANY,
        needs_extrusion ? _L("Set Extrude Height (mm) and click Import.")
                        : _L("Adjust parameters and click Import to evaluate."));
    top->Add(m_status, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

    auto* btns = new wxBoxSizer(wxHORIZONTAL);
    btns->AddStretchSpacer(1);
    m_btn_import = new wxButton(this, wxID_OK, _L("Import"));
    m_btn_cancel = new wxButton(this, wxID_CANCEL, _L("Cancel"));
    m_btn_import->SetDefault();
    btns->Add(m_btn_import, 0, wxRIGHT, 8);
    btns->Add(m_btn_cancel, 0);
    top->Add(btns, 0, wxEXPAND | wxALL, 8);

    m_btn_import->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_evaluate(); });
    m_btn_cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_evaluating) {
            cancel_evaluate();
        } else {
            EndModal(wxID_CANCEL);
        }
    });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) {
        if (m_evaluating)
            cancel_evaluate();
        EndModal(wxID_CANCEL);
    });

    SetSizer(top);
    SetMinSize(FromDIP(wxSize(460, 400)));
    SetSize(FromDIP(wxSize(520, 520)));
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    if (needs_extrusion)
        m_customizer->highlight_extrude_height(true);
}

PnpScadImportDialog::~PnpScadImportDialog()
{
    m_alive->store(false, std::memory_order_release);
    m_cancel_token.store(true, std::memory_order_release);
    if (m_worker.joinable())
        m_worker.join();
}

void PnpScadImportDialog::on_dpi_changed(const wxRect&) { Layout(); }
void PnpScadImportDialog::on_sys_color_changed() { wxGetApp().UpdateDlgDarkUI(this); }

void PnpScadImportDialog::set_busy(bool busy)
{
    m_evaluating = busy;
    m_customizer->set_controls_enabled(!busy);
    m_btn_import->Enable(!busy);
    m_btn_cancel->SetLabel(busy ? _L("Cancel Eval") : _L("Cancel"));
    Layout();
}

void PnpScadImportDialog::start_evaluate()
{
    if (m_evaluating)
        return;
    if (m_worker.joinable())
        m_worker.join();

    PnpScadEvalOptions opts;
    for (const auto& kv : m_customizer->collect_params())
        opts.params.push_back({kv.first, kv.second});
    const double h = m_customizer->extrude_height_mm();
    if (h > 0.0)
        opts.extrude_height_mm = h;
    opts.output_format = "stl";
    opts.timeout_ms    = PnpScadRunner::DEFAULT_TIMEOUT_MS;

    m_cancel_token.store(false, std::memory_order_release);
    m_customizer->highlight_extrude_height(false);
    set_busy(true);
    m_status->SetLabel(_L("Evaluating OpenSCAD script…"));

    const fs::path cli_path   = PnpBackend::get().cli_path();
    const fs::path scad_path  = m_scad_path;
    const fs::path out_path   = m_output_stl_path;
    auto           alive      = m_alive;
    m_worker = std::thread([this, alive, cli_path, scad_path, out_path, opts]() {
        PnpScadRunner runner(cli_path);
        PnpScadEvalResult res = runner.evaluate(
            PnpScadInput::from_file(scad_path, scad_path.filename().string()),
            opts, out_path, &m_cancel_token);
        if (!alive->load(std::memory_order_acquire))
            return;
        CallAfter([this, alive, res = std::move(res)]() mutable {
            if (!alive->load(std::memory_order_acquire))
                return;
            finish_evaluate(std::move(res));
        });
    });
}

void PnpScadImportDialog::cancel_evaluate()
{
    m_cancel_token.store(true, std::memory_order_release);
    m_status->SetLabel(_L("Cancelling evaluation…"));
}

void PnpScadImportDialog::finish_evaluate(PnpScadEvalResult res)
{
    if (m_worker.joinable())
        m_worker.join();
    set_busy(false);
    m_eval_result = std::move(res);

    if (m_eval_result.ok) {
        EndModal(wxID_OK);
        return;
    }
    if (m_eval_result.cancelled) {
        m_status->SetLabel(_L("Evaluation cancelled."));
        return;
    }

    const bool needs_ext = m_eval_result.error && m_eval_result.error->code == "SCAD_NEEDS_EXTRUSION";
    m_customizer->highlight_extrude_height(needs_ext);

    const std::string diag = scad_format_diagnostics(m_source_text, m_eval_result.diagnostics, m_eval_result.error);
    m_diagnostics->SetValue(wxString::FromUTF8(diag));
    m_diagnostics->Show(!diag.empty());
    m_status->SetLabel(needs_ext
        ? _L("2D output detected — enter an Extrude Height (mm) and click Import.")
        : _L("OpenSCAD evaluation failed — see diagnostics above."));
    Layout();
}

// ---------------------------------------------------------------------------
// Prepare-tab smart `.scad` import helper
// ---------------------------------------------------------------------------

bool load_scad_file_for_plater(wxWindow*        parent,
                               const fs::path&  scad_path,
                               LoadStrategy     strategy,
                               bool             silence,
                               ProgressDialog*  progress_dlg,
                               bool&            is_user_cancel,
                               Model&           out_model,
                               std::string&     error_out)
{
    if (!PnpBackend::get().available() || !PnpBackend::get().scad_available()) {
        error_out = into_u8(_L("OpenSCAD import is unavailable: the configured pnp_cli backend does not have OpenSCAD support enabled."));
        return false;
    }

    const fs::path    cli_path    = PnpBackend::get().cli_path();
    const std::string source_text = read_utf8_file_best_effort(scad_path);
    const std::string label       = scad_path.filename().string();

    // Helper: run a background task while pumping the Plater ProgressDialog and honoring Cancel.
    auto run_with_progress = [&](const wxString& msg, auto&& work_fn) {
        std::atomic<bool> cancel_token{false};
        std::atomic<bool> done{false};
        std::thread worker([&]() {
            work_fn(&cancel_token);
            done.store(true, std::memory_order_release);
        });
        while (!done.load(std::memory_order_acquire)) {
            if (progress_dlg != nullptr) {
                if (!progress_dlg->Pulse(msg) || progress_dlg->WasCancelled()) {
                    cancel_token.store(true, std::memory_order_release);
                    is_user_cancel = true;
                }
            }
            wxYield();
            wxMilliSleep(25);
        }
        worker.join();
    };

    // 1. Fast inspect pass to discover Customizer parameters (and catch syntax errors up front).
    PnpScadInspectResult inspect_res;
    run_with_progress(wxString::Format(_L("Inspecting OpenSCAD: %s"), from_path(scad_path.filename())),
        [&](const std::atomic<bool>* cancel) {
            PnpScadRunner runner(cli_path);
            inspect_res = runner.inspect(PnpScadInput::from_file(scad_path, label), cancel);
        });

    if (inspect_res.cancelled || is_user_cancel) {
        is_user_cancel = true;
        return false;
    }
    if (!inspect_res.ok) {
        error_out = scad_format_diagnostics(source_text, inspect_res.diagnostics, inspect_res.error);
        if (error_out.empty())
            error_out = "OpenSCAD inspect failed.";
        return false;
    }

    // RAII temp STL path so we never leak temp meshes on cancel or failure.
    const fs::path temp_stl = scad_make_temp_stl_path("orca_scad_prepare");
    ScopeGuard cleanup_temp([&temp_stl]() {
        boost::system::error_code ec;
        fs::remove(temp_stl, ec);
    });

    auto open_import_dialog = [&](bool needs_extrusion, const std::string& init_diag) -> bool {
        const bool was_shown = (progress_dlg != nullptr && progress_dlg->IsShown());
        if (was_shown)
            progress_dlg->Hide();
        PnpScadImportDialog dlg(parent, scad_path, source_text, inspect_res.params,
                                temp_stl, needs_extrusion, init_diag);
        const int rc = dlg.ShowModal();
        if (was_shown)
            progress_dlg->Show();
        if (rc != wxID_OK) {
            is_user_cancel = true;
            return false;
        }
        return true;
    };

    // 2. Smart import: dialog if parameters exist; otherwise direct eval (falling back to dialog on 2D).
    if (!inspect_res.params.empty() && !silence) {
        if (!open_import_dialog(/*needs_extrusion=*/false, {}))
            return false;
    } else {
        PnpScadEvalResult eval_res;
        PnpScadEvalOptions opts;
        opts.output_format = "stl";
        opts.timeout_ms    = PnpScadRunner::DEFAULT_TIMEOUT_MS;

        run_with_progress(wxString::Format(_L("Evaluating OpenSCAD: %s"), from_path(scad_path.filename())),
            [&](const std::atomic<bool>* cancel) {
                PnpScadRunner runner(cli_path);
                eval_res = runner.evaluate(PnpScadInput::from_file(scad_path, label), opts, temp_stl, cancel);
            });

        if (eval_res.cancelled || is_user_cancel) {
            is_user_cancel = true;
            return false;
        }
        if (!eval_res.ok) {
            const std::string diag = scad_format_diagnostics(source_text, eval_res.diagnostics, eval_res.error);
            if (!silence && eval_res.error && eval_res.error->code == "SCAD_NEEDS_EXTRUSION") {
                if (!open_import_dialog(/*needs_extrusion=*/true, diag))
                    return false;
            } else {
                error_out = diag.empty() ? std::string("OpenSCAD evaluation failed.") : diag;
                return false;
            }
        }
    }

    // 3. Load evaluated STL mesh into Model and stamp original `.scad` object/volume names.
    out_model = Model::read_from_file(temp_stl.string(), nullptr, nullptr, strategy);
    const std::string stem = scad_path.stem().string();
    const std::string full = scad_path.string();
    for (ModelObject* obj : out_model.objects) {
        obj->name       = stem;
        obj->input_file = full;
        for (ModelVolume* vol : obj->volumes) {
            vol->name              = stem;
            vol->source.input_file = full;
        }
    }
    return true;
}

} // namespace GUI
} // namespace Slic3r
