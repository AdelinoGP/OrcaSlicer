#include "GLGizmoFdmSupports.hpp"

#include "libslic3r/Model.hpp"
//BBS
#include "libslic3r/Layer.hpp"
#include "libslic3r/Thread.hpp"

//#include "slic3r/GUI/3DScene.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/Shortcuts.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/Utils/UndoRedo.hpp"
#include "GLGizmoUtils.hpp"
// PNP fork (pnp handoff item 13): support-preview overlay via pnp_cli.
#include "slic3r/GUI/PnpSupportPreview.hpp"
#include "slic3r/GUI/PnpModelExport.hpp"
#include "slic3r/GUI/PnpBackend.hpp"
#include "slic3r/GUI/PnpConfigTranslator.hpp"
#include "slic3r/GUI/NotificationManager.hpp"

#include <glad/gl.h>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include <boost/log/trivial.hpp>

namespace Slic3r::GUI {

GLGizmoFdmSupports::GLGizmoFdmSupports(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id)
    : GLGizmoPainterBase(parent, icon_filename, sprite_id), m_current_tool(ImGui::CircleButtonIcon)
{
    m_tool_type = ToolType::BRUSH;
    m_cursor_type = TriangleSelector::CursorType::CIRCLE;
}

void GLGizmoFdmSupports::on_shutdown()
{
    clear_overlay_volumes();
    //BBS
    //wait the thread
    if (m_thread.joinable()) {
        Print *print = m_print_instance.print_object->print();
        if (print) {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "cancel the print";
            print->cancel();
        }
        //join the thread
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "try to join thread for 2000 ms";
        auto ret = m_thread.try_join_for(boost::chrono::milliseconds(2000));
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "join thread returns "<<ret;
    }

    m_print_instance.print_object = NULL;
    m_print_instance.model_instance = NULL;

    m_highlight_by_angle_threshold_deg = 0.f;
    m_parent.use_slope(false);
    m_parent.toggle_model_objects_visibility(true);
}

//BBS: add on_open
void GLGizmoFdmSupports::on_opening()
{
    m_angle_threshold_deg = 40;
    m_parent.set_slope_normal_angle(90.f - m_angle_threshold_deg);
    if (! m_parent.is_using_slope()) {
        m_parent.use_slope(true);
        m_parent.set_as_dirty();
    }
    m_print_instance.print_object = NULL;
    m_print_instance.model_instance = NULL;
    m_edit_state = state_idle;

    m_volume_ready = false;
    m_volume_valid = false;
}

std::string GLGizmoFdmSupports::on_get_name() const
{
    return _u8L("Support Painting");
}

bool GLGizmoFdmSupports::on_init()
{
    // BBS
    m_shortcut = Shortcut::GizmoFdmSupports;

    m_desc["perform"]            = _L("Apply");
    m_desc["on_overhangs_only"]  = _L("On highlighted overhangs only");
    m_desc["remove_all"]         = _L("Erase all");
    m_desc["highlight_by_angle"] = _L("Highlight overhangs");
    m_desc["tool_type"]          = _L("Tool type");
    m_desc["gap_fill"]           = _L("Gap fill");
    m_desc["reset_direction"]    = _L("Reset direction");
    m_desc["clipping_of_view"]   = _L("Section view");
    m_desc["cursor_size"]        = _L("Brush size");
    m_desc["smart_fill_angle"]   = _L("Smart fill angle");
    m_desc["gap_area"]           = _L("Gap area");


    const wxString ctrl  = GUI::shortkey_ctrl_prefix();
    const wxString alt   = GUI::shortkey_alt_prefix();
    const wxString shift = GUI::shortkey_shift_prefix();

    std::pair<wxString, wxString> enforce_shortcut  = {_L("Left mouse button"),         _L("Enforce supports")};
    std::pair<wxString, wxString> block_shortcut    = {_L("Right mouse button"),        _L("Block supports")};
    std::pair<wxString, wxString> remove_shortcut   = {shift + _L("Left mouse button"), _L("Erase")};
    std::pair<wxString, wxString> clipping_shortcut = {alt + _L("Mouse wheel"),         m_desc["clipping_of_view"]};

    m_shortcuts_brush = {
        enforce_shortcut, 
        block_shortcut, 
        remove_shortcut,
        {ctrl + _L("Mouse wheel"), m_desc["cursor_size"]},
        clipping_shortcut
    };

    m_shortcuts_bucket_fill = {
        enforce_shortcut, 
        block_shortcut, 
        remove_shortcut,
        {ctrl + _L("Mouse wheel"),  m_desc["smart_fill_angle"]},
        clipping_shortcut
    };

    m_shortcuts_gap_fill = {
        {ctrl + _L("Mouse wheel"), _L("Gap area")}
    };

    memset(&m_print_instance, 0, sizeof(m_print_instance));
    return true;
}

void GLGizmoFdmSupports::render_painter_gizmo()
{
    const Selection& selection = m_parent.get_selection();

    glsafe(::glEnable(GL_BLEND));
    glsafe(::glEnable(GL_DEPTH_TEST));

    render_triangles(selection);
    //BBS: draw support volumes (generalized named overlay buckets)
    if (m_volume_ready && !m_overlay_volumes.empty() && (m_edit_state != state_generating))
    {
        // PNP fork: render_triangles() stops mm_gouraud on exit, and
        // GLVolume::render() bails out when no program is current — the
        // overlay was silently invisible. Bind the object shader and feed it
        // the same uniforms GLVolumeCollection::render sets, with an identity
        // volume transform (the mesh is already in plate coordinates).
        GLShaderProgram* shader = wxGetApp().get_shader("gouraud");
        if (shader != nullptr) {
            shader->start_using();
            const Camera& camera = wxGetApp().plater()->get_camera();
            const Transform3d& view_matrix = camera.get_view_matrix();
            const ClippingPlaneDataWrapper clp_data = this->get_clipping_plane_data();
            shader->set_uniform("view_model_matrix", view_matrix);
            shader->set_uniform("projection_matrix", camera.get_projection_matrix());
            shader->set_uniform("view_normal_matrix", (Matrix3d)view_matrix.matrix().block(0, 0, 3, 3));
            shader->set_uniform("volume_world_matrix", Transform3d::Identity());
            shader->set_uniform("slope.actived", false);
            shader->set_uniform("slope.normal_z", 0.f);
            shader->set_uniform("slope.up_direction", Vec3f(Vec3f::UnitZ()));
            const Matrix3f identity3 = Matrix3f::Identity();
            shader->set_uniform("slope.volume_world_normal_matrix", identity3);
            shader->set_uniform("z_range", clp_data.z_range);
            shader->set_uniform("clipping_plane", clp_data.clp_dataf);
            shader->set_uniform("use_color_clip_plane", false);
            shader->set_uniform("is_outline", false);
            shader->set_uniform("print_volume.type", -1);
            shader->set_uniform("extruder_printable_heights", std::array<float, 3>{0.f, 0.f, 0.f});
            // simple_render() draws with the GLModel's own color, not
            // GLVolume::render_color; without this the overlay comes out black.
            const auto render_volume = [](GLVolume* volume) {
                if (volume == nullptr)
                    return;
                volume->model.set_color(volume->render_color);
                volume->render();
            };
            // Colours are set at consume time: body by family, interface band
            // constant, module overlays by their declared RGB.
            for (size_t i = 0; i < m_overlay_volumes.size(); ++i) {
                if (i < m_overlay_bucket_visible.size() && m_overlay_bucket_visible[i] == 0)
                    continue;
                render_volume(m_overlay_volumes[i]);
            }
            shader->stop_using();
        }
    }

    m_c->object_clipper()->render_cut();
    m_c->instances_hider()->render_cut();
    render_cursor();

    glsafe(::glDisable(GL_BLEND));
}

bool GLGizmoFdmSupports::on_tool_shortcut(Shortcut shortcut)
{
    switch (shortcut) {
    case Shortcut::PaintToolFill:    m_current_tool = ImGui::FillButtonIcon; break;
    case Shortcut::PaintToolSphere:  m_current_tool = ImGui::SphereButtonIcon; break;
    case Shortcut::PaintToolCircle:  m_current_tool = ImGui::CircleButtonIcon; break;
    case Shortcut::PaintToolGapFill: m_current_tool = ImGui::GapFillIcon; break;
    default: return false;
    }
    return true;
}

void GLGizmoFdmSupports::on_set_state()
{
    GLGizmoPainterBase::on_set_state();

    if (get_state() == On) {
        m_support_threshold_angle = -1;
    }
    else if (get_state() == Off) {
        ModelObject* mo = m_c->selection_info()->model_object();
        if (mo) Slic3r::save_object_mesh(*mo);
    }
}

void GLGizmoFdmSupports::on_render_input_window(float x, float y, float bottom_limit)
{
    init_print_instance();
    if (! m_c->selection_info()->model_object())
        return;

    float  scale       = m_parent.get_scale();
    #ifdef WIN32
        int dpi = get_dpi_for_window(wxGetApp().GetTopWindow());
        scale *= (float) dpi / (float) DPI_DEFAULT;
    #endif // WIN32

    // BBS
    wchar_t old_tool = m_current_tool;

    int support_threshold_angle = get_selection_support_threshold_angle();
    // when support painting tool is on, reset highlight threshold angle
    if (m_support_threshold_angle == -1) {
        m_highlight_by_angle_threshold_deg = support_threshold_angle;
        m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
    }
    m_support_threshold_angle = support_threshold_angle;

    const float approx_height = m_imgui->scaled(23.f);
    y = std::min(y, bottom_limit - approx_height);

    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);

    //BBS
    ImGuiWrapper::push_toolbar_style(m_parent.get_scale());
    float f_scale = m_parent.get_gizmos_manager().get_layout_scale();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f * f_scale));

    GizmoImguiBegin(get_name(), ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    // First calculate width of all the texts that are could possibly be shown. We will decide set the dialog width based on that:
    const float space_size = m_imgui->get_style_scaling() * 8;
    const float clipping_slider_left    = m_imgui->calc_text_size(m_desc.at("clipping_of_view")).x + m_imgui->scaled(1.5f);
    const float cursor_slider_left      = m_imgui->calc_text_size(m_desc.at("cursor_size")).x + m_imgui->scaled(1.5f);
    const float gap_fill_slider_left    = m_imgui->calc_text_size(m_desc.at("gap_fill")).x + m_imgui->scaled(1.5f);
    const float highlight_slider_left   = m_imgui->calc_text_size(m_desc.at("highlight_by_angle")).x + m_imgui->scaled(1.5f);
    const float reset_button_slider_left = m_imgui->calc_text_size(m_desc.at("reset_direction")).x + m_imgui->scaled(1.5f) + ImGui::GetStyle().FramePadding.x * 2;
    const float on_overhangs_only_width  = m_imgui->calc_text_size(m_desc["on_overhangs_only"]).x + m_imgui->scaled(1.5f);
    const float filter_btn_width        = m_imgui->calc_text_size(m_desc.at("perform")).x + m_imgui->scaled(1.5f);
    const float gap_area_txt_width = m_imgui->calc_text_size(m_desc.at("gap_area")).x + m_imgui->scaled(1.5f);
    const float smart_fill_angle_txt_width = m_imgui->calc_text_size(m_desc.at("smart_fill_angle")).x + m_imgui->scaled(1.5f);
    const float buttons_width           = filter_btn_width + m_imgui->scaled(1.5f);
    const float empty_button_width      = m_imgui->calc_button_size("").x;

    const float tips_width           = m_imgui->calc_text_size(_L("Auto support threshold angle: ") + " 90 ").x + m_imgui->scaled(1.5f);
    const float minimal_slider_width = m_imgui->scaled(4.f);

    float caption_max    = 0.f;
    float total_text_max = 0.f;
    for (const auto &t : std::array<std::string, 5>{"enforce", "block", "remove", "cursor_size", "clipping_of_view"}) {
        caption_max    = std::max(caption_max, m_imgui->calc_text_size(m_desc[t + "_caption"]).x);
        total_text_max = std::max(total_text_max, m_imgui->calc_text_size(m_desc[t]).x);
    }
    total_text_max += caption_max + m_imgui->scaled(1.f);
    caption_max += m_imgui->scaled(1.f);

    const float sliders_left_width = std::max(gap_area_txt_width, std::max(smart_fill_angle_txt_width, std::max(reset_button_slider_left, std::max(std::max(cursor_slider_left, clipping_slider_left), std::max(highlight_slider_left, gap_fill_slider_left)))));
    const float slider_icon_width  = m_imgui->get_slider_icon_size().x;
    const float max_tooltip_width = ImGui::GetFontSize() * 20.0f;

    const float sliders_width = m_imgui->scaled(7.0f);
    const float drag_left_width = ImGui::GetStyle().WindowPadding.x + sliders_width - space_size;

    float drag_pos_times     = 0.7;

    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc.at("tool_type"));
    std::array<wchar_t, 4> tool_ids = { ImGui::CircleButtonIcon, ImGui::SphereButtonIcon, ImGui::FillButtonIcon, ImGui::GapFillIcon };
    std::array<wchar_t, 4> icons;
    if (m_is_dark_mode)
        icons = { ImGui::CircleButtonDarkIcon, ImGui::SphereButtonDarkIcon, ImGui::FillButtonDarkIcon, ImGui::GapFillDarkIcon };
    else
        icons = { ImGui::CircleButtonIcon, ImGui::SphereButtonIcon, ImGui::FillButtonIcon, ImGui::GapFillIcon };

    std::array<wxString, 4> tool_tips = { _L("Circle"), _L("Sphere"), _L("Fill"), _L("Gap Fill") };
    for (int i = 0; i < tool_ids.size(); i++) {
        //std::string  str_label = std::string("##");
        //std::wstring btn_name = icons[i] + boost::nowide::widen(str_label);

        if (i != 0) ImGui::SameLine((empty_button_width + m_imgui->scaled(1.75f)) * i + m_imgui->scaled(1.3f));

        bool is_active = m_current_tool == tool_ids[i];
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding  , 3.f * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding   , ImVec2(4.f * scale, 4.f * scale));
        ImGui::PushStyleColor(ImGuiCol_Text         , ImVec4(1,1,1,1)); // ORCA Fixes icon rendered without colors while using Light theme
        ImGui::PushStyleColor(ImGuiCol_Button       , is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(.6f,.6f,.6f,.2f)); // ORCA
        ImGui::PushStyleColor(ImGuiCol_ButtonActive , is_active ? ImVec4(0.f, .59f, .53f, .30f) : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_Border       , is_active ? ImGuiWrapper::COL_ORCA        : ImVec4(0,0,0,0));         // ORCA
        ImGui::PushStyleColor(ImGuiCol_BorderActive , is_active ? ImGuiWrapper::COL_ORCA        : ImVec4(0,0,0,0));         // ORCA matched color for fixing flicker on click
        bool btn_clicked = m_imgui->glyph_button(icons[i], ImVec2(16.f  * scale, 16.f  * scale)); // ORCA glyph_button for fixing unequal paddings
        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(3);

        if (btn_clicked && m_current_tool != tool_ids[i]) {
            m_current_tool = tool_ids[i];
            for (auto& triangle_selector : m_triangle_selectors) {
                triangle_selector->seed_fill_unselect_all_triangles();
                triangle_selector->request_update_render_data();
            }
        }

        if (ImGui::IsItemHovered()) {
            m_imgui->tooltip(tool_tips[i], max_tooltip_width);
        }
    }

    if (m_current_tool != old_tool)
        this->tool_changed(old_tool, m_current_tool);

    ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 0.1));

    if (m_current_tool == ImGui::CircleButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::CIRCLE;
        m_tool_type = ToolType::BRUSH;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc.at("cursor_size"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##cursor_radius", &m_cursor_radius, CursorRadiusMin, CursorRadiusMax, "%.2f", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##cursor_radius_input", &m_cursor_radius, 0.05f, 0.0f, 0.0f, "%.2f");

        if (m_imgui->bbl_checkbox(_L("Vertical"), m_vertical_only)) {
            if (m_vertical_only) {
                m_horizontal_only = false;
            }
        }
        if (m_imgui->bbl_checkbox(_L("Horizontal"), m_horizontal_only)) {
            if (m_horizontal_only) {
                m_vertical_only = false;
            }
        }
    } else if (m_current_tool == ImGui::SphereButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::SPHERE;
        m_tool_type = ToolType::BRUSH;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc.at("cursor_size"));
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        m_imgui->bbl_slider_float_style("##cursor_radius", &m_cursor_radius, CursorRadiusMin, CursorRadiusMax, "%.2f", 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##cursor_radius_input", &m_cursor_radius, 0.05f, 0.0f, 0.0f, "%.2f");

        if (m_imgui->bbl_checkbox(_L("Vertical"), m_vertical_only)) {
            if (m_vertical_only) {
                m_horizontal_only = false;
            }
        }
        if (m_imgui->bbl_checkbox(_L("Horizontal"), m_horizontal_only)) {
            if (m_horizontal_only) {
                m_vertical_only = false;
            }
        }
    } else if (m_current_tool == ImGui::FillButtonIcon) {
        m_cursor_type = TriangleSelector::CursorType::POINTER;
        m_tool_type = ToolType::SMART_FILL;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc["smart_fill_angle"]);
        std::string format_str = std::string("%.f") + I18N::translate_utf8("°",
                                                                            "Face angle threshold,"
                                                                            "placed after the number with no whitespace in between.");
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        if (m_imgui->bbl_slider_float_style("##smart_fill_angle", &m_smart_fill_angle, SmartFillAngleMin, SmartFillAngleMax,
                                            format_str.data(), 1.0f, true))
            for (auto& triangle_selector : m_triangle_selectors) {
                triangle_selector->seed_fill_unselect_all_triangles();
                triangle_selector->request_update_render_data();
            }
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##smart_fill_angle_input", &m_smart_fill_angle, 0.05f, 0.0f, 0.0f, "%.2f");
    } else if (m_current_tool == ImGui::GapFillIcon) {
        m_tool_type = ToolType::GAP_FILL;
        m_cursor_type = TriangleSelector::CursorType::POINTER;

        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc["gap_area"]);
        ImGui::SameLine(sliders_left_width);
        ImGui::PushItemWidth(sliders_width);
        std::string format_str = std::string("%.2f") + I18N::translate_utf8("", "Triangle patch area threshold,""triangle patch will be merged to neighbor if its area is less than threshold");
        m_imgui->bbl_slider_float_style("##gap_area", &TriangleSelectorPatch::gap_area, TriangleSelectorPatch::GapAreaMin, TriangleSelectorPatch::GapAreaMax, format_str.data(), 1.0f, true);
        ImGui::SameLine(drag_left_width + sliders_left_width);
        ImGui::PushItemWidth(1.5 * slider_icon_width);
        ImGui::BBLDragFloat("##gap_area_input", &TriangleSelectorPatch::gap_area, 0.05f, 0.0f, 0.0f, "%.2f");

        // Apply gap fill button
        if (m_imgui->button(m_desc.at("perform"))) {
            Plater::TakeSnapshot snapshot(wxGetApp().plater(), "Reset selection", UndoRedo::SnapshotType::GizmoAction);

            for (int i = 0; i < m_triangle_selectors.size(); i++) {
                TriangleSelectorPatch* ts_mm = dynamic_cast<TriangleSelectorPatch*>(m_triangle_selectors[i].get());
                ts_mm->update_selector_triangles();
                ts_mm->request_update_render_data(true);
            }
            update_model_object();
            m_parent.set_as_dirty();
        }
    }

    if (m_current_tool != ImGui::GapFillIcon) {
        m_imgui->bbl_checkbox(m_desc["on_overhangs_only"], m_paint_on_overhangs_only);
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(format_wxstr(_L("Allows painting only on facets selected by: \"%1%\""), m_desc["highlight_by_angle"]),
                             max_tooltip_width);
    }


    ImGui::Separator();
    float position_before_text_y = ImGui::GetCursorPos().y;
    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc["highlight_by_angle"]);
    ImGui::AlignTextToFramePadding();
    float position_after_text_y = ImGui::GetCursorPos().y;
    ImGui::SameLine(sliders_left_width);

    float slider_height = m_imgui->get_slider_float_height();
    // Makes slider to be aligned to bottom of the multi-line text.
    float slider_start_position_y = std::max(position_before_text_y, position_after_text_y - slider_height);
    ImGui::SetCursorPosY(slider_start_position_y);

    std::string format_str = std::string("%.f");
    ImGui::PushItemWidth(sliders_width);
    wxString tooltip = _L("Highlight faces according to overhang angle.");
    if (m_imgui->bbl_slider_float_style("##angle_threshold_deg", &m_highlight_by_angle_threshold_deg, 0.f, 90.f, format_str.data(), 1.0f, true, tooltip)) {
        m_parent.set_slope_normal_angle(90.f - m_highlight_by_angle_threshold_deg);
        if (!m_parent.is_using_slope()) {
            m_parent.use_slope(true);
            m_parent.set_as_dirty();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        if (m_support_threshold_angle != 0) {
            wxString str_tooltip = (_L("Auto support threshold angle: ") + std::to_string(m_support_threshold_angle));
            m_imgui->text_colored(ImGuiWrapper::COL_WINDOW_BG, str_tooltip);
        } else {
            wxString s_tooltip = (_L("No auto support"));
            m_imgui->text_colored(ImGuiWrapper::COL_WINDOW_BG, s_tooltip);
        }
        ImGui::EndTooltip();
    }
    ImGui::SameLine(drag_left_width + sliders_left_width);
    ImGui::PushItemWidth(1.5 * slider_icon_width);
    ImGui::BBLDragFloat("##angle_threshold_deg_input", &m_highlight_by_angle_threshold_deg, 0.05f, 0.0f, 0.0f, "%.2f");

    ImGui::Separator();
    if (m_c->object_clipper()->get_position() == 0.f) {
        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_desc.at("clipping_of_view"));
    }
    else {
        if (m_imgui->button(m_desc.at("reset_direction"))) {
            wxGetApp().CallAfter([this]() {
                    m_c->object_clipper()->set_position_by_ratio(-1., false);
                });
        }
    }
    auto clp_dist = float(m_c->object_clipper()->get_position());
    ImGui::SameLine(sliders_left_width);
    ImGui::PushItemWidth(sliders_width);
    bool b_bbl_slider_float = m_imgui->bbl_slider_float_style("##clp_dist", &clp_dist, 0.f, 1.f, "%.2f", 1.0f, true);

    ImGui::SameLine(drag_left_width + sliders_left_width);
    ImGui::PushItemWidth(1.5 * slider_icon_width);
    bool b_drag_input = ImGui::BBLDragFloat("##clp_dist_input", &clp_dist, 0.05f, 0.0f, 0.0f, "%.2f");

    if (b_bbl_slider_float || b_drag_input) m_c->object_clipper()->set_position_by_ratio(clp_dist, true);
    
    ImGui::Separator();

    render_tooltip_button(x, y);

    ImGui::SameLine();
    m_imgui->disabled_begin(m_c->selection_info()->model_object()->is_fdm_support_painted() == false);
    if (m_imgui->button(m_desc.at("remove_all"))) {
        Plater::TakeSnapshot snapshot(wxGetApp().plater(), "Reset selection", UndoRedo::SnapshotType::GizmoAction);
        ModelObject *        mo  = m_c->selection_info()->model_object();
        int                  idx = -1;
        for (ModelVolume *mv : mo->volumes)
            if (mv->is_model_part()) {
                ++idx;
                m_triangle_selectors[idx]->reset();
                m_triangle_selectors[idx]->request_update_render_data(true);
            }

        update_model_object();
        m_parent.set_as_dirty();
    }
    m_imgui->disabled_end();

    // PNP fork (pnp handoff item 13): explicit regeneration. A run is a full
    // pnp prepass, so it is on demand rather than on every stroke.
    ImGui::Separator();
    consume_support_preview();
    const bool generating = (m_edit_state == state_generating);
    m_imgui->disabled_begin(generating);
    if (m_imgui->button(generating ? _L("Generating support preview...") : _L("Preview supports"))) {
        request_support_preview();
    }
    m_imgui->disabled_end();
    if (m_preview_stale && !generating) {
        ImGui::SameLine();
        m_imgui->text(_L("(painting changed; preview is out of date)"));
    }
    // PnpModularFrontendMap ticket 12: per-bucket overlay visibility toggles.
    if (!m_overlay_volumes.empty()) {
        ImGui::Separator();
        m_imgui->text(_L("Overlay buckets"));
        for (size_t i = 0; i < m_overlay_volumes.size(); ++i) {
            bool visible = (i >= m_overlay_bucket_visible.size()) || m_overlay_bucket_visible[i] != 0;
            const std::string label = (i < m_overlay_bucket_names.size() && !m_overlay_bucket_names[i].empty())
                                          ? m_overlay_bucket_names[i]
                                          : ("bucket " + std::to_string(i));
            if (ImGui::Checkbox(label.c_str(), &visible)) {
                if (i >= m_overlay_bucket_visible.size())
                    m_overlay_bucket_visible.resize(m_overlay_volumes.size(), 1);
                m_overlay_bucket_visible[i] = visible ? 1 : 0;
                m_parent.set_as_dirty();
            }
        }
    }

    ImGui::SameLine();
    GLGizmoUtils::begin_right_aligned_buttons({_L("Done")});
    if (m_imgui->button(_L("Done"))) {
        m_parent.reset_all_gizmos();
    }

    GizmoImguiEnd();

    // BBS
    ImGui::PopStyleVar(1); // ImGuiStyleVar_FramePadding
    ImGuiWrapper::pop_toolbar_style();
}

void GLGizmoFdmSupports::tool_changed(wchar_t old_tool, wchar_t new_tool)
{
    if ((old_tool == ImGui::GapFillIcon && new_tool == ImGui::GapFillIcon) ||
        (old_tool != ImGui::GapFillIcon && new_tool != ImGui::GapFillIcon))
        return;

    for (auto& selector_ptr : m_triangle_selectors) {
        TriangleSelectorPatch* tsp = dynamic_cast<TriangleSelectorPatch*>(selector_ptr.get());
        tsp->set_filter_state(new_tool == ImGui::GapFillIcon);
    }
}

void GLGizmoFdmSupports::render_tooltip_button(float x, float y) {
    auto get_shortcuts = [this]() -> std::vector<std::pair<wxString, wxString>> {
        switch (m_current_tool) {
            case ImGui::CircleButtonIcon:
            case ImGui::SphereButtonIcon:
                return m_shortcuts_brush;
            case ImGui::FillButtonIcon:
                return m_shortcuts_bucket_fill;
            case ImGui::GapFillIcon:
                return m_shortcuts_gap_fill;
            default:
                return {};
        }
    };
    
    GLGizmoUtils::render_tooltip_button(m_imgui, m_parent, get_shortcuts(), x, y);
}

// BBS
int GLGizmoFdmSupports::get_selection_support_threshold_angle()
{
    auto sel_info = m_c->selection_info();
    if (sel_info == nullptr)
        return -1;

    const DynamicPrintConfig& obj_cfg = sel_info->model_object()->config.get();
    const DynamicPrintConfig& glb_cfg = wxGetApp().preset_bundle->prints.get_edited_preset().config;
    bool enable_support = obj_cfg.option("enable_support") ? obj_cfg.opt_bool("enable_support") : glb_cfg.opt_bool("enable_support");
    SupportType support_type = obj_cfg.option("support_type") ? obj_cfg.opt_enum<SupportType>("support_type") : glb_cfg.opt_enum<SupportType>("support_type");
    int support_threshold_angle = obj_cfg.option("support_threshold_angle") ? obj_cfg.opt_int("support_threshold_angle") : glb_cfg.opt_int("support_threshold_angle");

    bool auto_support = enable_support && is_auto(support_type);
    return auto_support ? support_threshold_angle : 0;
}

void GLGizmoFdmSupports::select_facets_by_angle(float threshold_deg, bool block)
{
    float threshold = (float(M_PI)/180.f)*threshold_deg;
    const Selection& selection = m_parent.get_selection();
    const ModelObject* mo = m_c->selection_info()->model_object();
    const ModelInstance* mi = mo->instances[selection.get_instance_idx()];

    int mesh_id = -1;
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++mesh_id;

        const Transform3d trafo_matrix = mi->get_matrix_no_offset() * mv->get_matrix_no_offset();
        Vec3f down  = (trafo_matrix.inverse() * (-Vec3d::UnitZ())).cast<float>().normalized();
        Vec3f limit = (trafo_matrix.inverse() * Vec3d(std::sin(threshold), 0, -std::cos(threshold))).cast<float>().normalized();

        float dot_limit = limit.dot(down);

        // Now calculate dot product of vert_direction and facets' normals.
        int idx = 0;
        const indexed_triangle_set &its = mv->mesh().its;
        for (const stl_triangle_vertex_indices &face : its.indices) {
            if (its_face_normal(its, face).dot(down) > dot_limit) {
                m_triangle_selectors[mesh_id]->set_facet(idx, block ? EnforcerBlockerType::BLOCKER : EnforcerBlockerType::ENFORCER);
                m_triangle_selectors.back()->request_update_render_data();
            }
            ++ idx;
        }
    }

    Plater::TakeSnapshot snapshot(wxGetApp().plater(), block ? "Block supports by angle"
                                                    : "Add supports by angle");
    update_model_object();
    m_parent.set_as_dirty();
}

//BBS: remove const
void GLGizmoFdmSupports::update_model_object()
{
    bool updated = false;
    ModelObject* mo = m_c->selection_info()->model_object();
    int idx = -1;
    for (ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;
        ++idx;
        updated |= mv->supported_facets.set(*m_triangle_selectors[idx].get());
    }

    if (updated) {
        const ModelObjectPtrs& mos = wxGetApp().model().objects;
        wxGetApp().obj_list()->update_info_items(std::find(mos.begin(), mos.end(), mo) - mos.begin());

        m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
    }

    //BBS: invalid volume_support status
    invalid_support_volumes(true);
}

//BBS
void GLGizmoFdmSupports::update_from_model_object(bool first_update)
{
    wxBusyCursor wait;

    const ModelObject* mo = m_c->selection_info()->model_object();
    m_triangle_selectors.clear();
    //BBS: add timestamp logic
    m_volume_timestamps.clear();

    int volume_id = -1;
    std::vector<ColorRGBA> ebt_colors;
    ebt_colors.push_back(GLVolume::NEUTRAL_COLOR);
    ebt_colors.push_back(TriangleSelectorGUI::enforcers_color);
    ebt_colors.push_back(TriangleSelectorGUI::blockers_color);
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++volume_id;

        // This mesh does not account for the possible Z up SLA offset.
        const TriangleMesh* mesh = &mv->mesh();
        m_triangle_selectors.emplace_back(std::make_unique<TriangleSelectorPatch>(*mesh, ebt_colors));
        // Reset of TriangleSelector is done inside TriangleSelectorGUI's constructor, so we don't need it to perform it again in deserialize().
        m_triangle_selectors.back()->deserialize(mv->supported_facets.get_data(), false);
        m_triangle_selectors.back()->request_update_render_data();

        //BBS: add timestamp logic
        m_volume_timestamps.emplace_back(mv->supported_facets.timestamp());
    }

    //BBS: invalid volume_support status
    invalid_support_volumes(true);
}

PainterGizmoType GLGizmoFdmSupports::get_painter_type() const
{
    return PainterGizmoType::FDM_SUPPORTS;
}

wxString GLGizmoFdmSupports::handle_snapshot_action_name(bool shift_down, GLGizmoPainterBase::Button button_down) const
{
    // BBS remove _L()
    wxString action_name;
    if (shift_down)
        action_name = ("Unselect all");
    else {
        if (button_down == Button::Left)
            action_name = ("Enforce supports");
        else
            action_name = ("Block supports");
    }
    return action_name;
}

//BBS
void GLGizmoFdmSupports::init_print_instance()
{
    const PrintObject* print_object = NULL;
    PrintInstance print_instance = { 0 };
    const Print *print = m_parent.fff_print();

    if (!m_c->selection_info() || (m_print_instance.print_object))
    {
        //no selection or already got a print instance before
        return;
    }
    const ModelObject* model_object = m_c->selection_info()->model_object();
    int instance_index = m_c->selection_info()->get_active_instance();
    const ModelInstance* model_instance = model_object->instances[instance_index];

    //check the print
    if (!print)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",print invalid\n";
        return;
    }

    for (const PrintObject* object : print->objects())
    {
        if (object->model_object()->id() == model_object->id())
        {
            BOOST_LOG_TRIVIAL(trace) << __FUNCTION__ << ",found a PrintObject, id is" << model_object->id().id;
            print_object = object;
            break;
        }
    }

    //check the pring object
    if (!print_object)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",can not find a PrintObject\n";
        return;
    }

    //find the print instance
    for (const PrintInstance &instance : print_object->instances())
    {
        if (instance.model_instance->id() == model_instance->id())
        {
            BOOST_LOG_TRIVIAL(trace) << __FUNCTION__ << ",found a PrintInstance, id is" << model_instance->id().id;
            m_print_instance = instance;
            break;
        }
    }

    //check the pring object
    if (!m_print_instance.print_object)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",can not find a PrintInstance\n";
        return;
    }

    const PrintObjectConfig& config = m_print_instance.print_object->config();
    m_angle_threshold_deg = config.support_angle;
    m_is_tree_support = config.enable_support.value && is_tree(config.support_type.value);
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",get support_angle "<< m_angle_threshold_deg<<", is_tree "<<m_is_tree_support;

    return;
}

void GLGizmoFdmSupports::invalid_support_volumes(bool invalid_step)
{
    std::unique_lock<std::mutex> lck(m_mutex);
    m_volume_valid = false;

    if ((invalid_step) && (m_edit_state == state_generating) && m_print_instance.print_object)
    {
        Print *print = m_print_instance.print_object->print();
        if (print) {
            BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << "cancel the print";
            print->cancel();
        }
    }
    m_edit_state = state_idle;
    lck.unlock();

    return;
}

bool GLGizmoFdmSupports::need_regenerate_support_volumes()
{
    if (m_overlay_volumes.empty())
        return true;

    const ModelObject* mo = m_c->selection_info()->model_object();

    if (m_object_id != m_print_instance.print_object->id().id)
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",object_id changed from " << m_object_id << " to " << m_print_instance.print_object->id().id << ", need to regenerate";
        return true;
    }

    int volume_id = -1;
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;

        ++volume_id;
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",volume_id "<<volume_id<<", record_timestamp "<< m_volume_timestamps[volume_id]
                <<", current_timestamp "<<mv->supported_facets.timestamp();
        if (m_volume_timestamps[volume_id] != mv->supported_facets.timestamp())
        {
            return true;
        }
    }

    return false;
}

void GLGizmoFdmSupports::update_support_volumes()
{
    //PrintInstance m_print_instance = get_current_print_instance();

    if ((!m_print_instance.print_object))
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",invalid param, m_volume_ready="<< m_volume_ready;
        return;
    }

    if (m_volume_valid || !need_regenerate_support_volumes())
    {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",no need to regenerate support volume, return directly";

        std::unique_lock<std::mutex> lck(m_mutex);
        m_volume_ready = true;
        m_volume_valid = true;
        m_edit_state = state_ready;
        lck.unlock();
        return;
    }

    // PNP fork (pnp handoff item 13): the native support-preview worker went
    // away with Print::process, and pnp_cli grew a `support-preview` geometry
    // query in its place. Painting no longer *starts* a run — a run is a full
    // prepass — so this only records that the overlay on screen is now stale.
    // request_support_preview() is what spawns the worker.
    std::unique_lock<std::mutex> lck(m_mutex);
    m_preview_stale = !m_overlay_volumes.empty();
    m_volume_ready  = true;
    m_volume_valid  = true;
    m_edit_state    = state_ready;
    lck.unlock();
    return;
}

void GLGizmoFdmSupports::clear_overlay_volumes()
{
    for (GLVolume *volume : m_overlay_volumes)
        delete volume;
    m_overlay_volumes.clear();
    m_overlay_bucket_names.clear();
    m_overlay_bucket_visible.clear();
}

// PNP fork: export this plate and its config on the UI thread (the exporter
// reads Plater model state), then hand the slow part to the worker.
void GLGizmoFdmSupports::request_support_preview()
{
    if (m_edit_state == state_generating)
        return;

    const int plate_idx = wxGetApp().plater()->get_partplate_list().get_curr_plate_index();

    boost::filesystem::path dir =
        boost::filesystem::temp_directory_path() /
        boost::filesystem::unique_path("pnp-support-preview-%%%%%%%%");
    boost::system::error_code ec;
    boost::filesystem::create_directories(dir, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << __FUNCTION__ << ": cannot create " << dir.string() << ": " << ec.message();
        return;
    }

    const boost::filesystem::path model_path  = dir / "model.3mf";

    const DynamicPrintConfig full_config = wxGetApp().preset_bundle->full_config();
    PnpTranslationResult     translated  = PnpConfigTranslator::translate(full_config);
    // Same schema guard the slice path applies (PnpSlicingProcess): ticket 05's
    // identity pass widened what translate() emits to every key the backend
    // declares, and ticket 01 found 86 of those identity rows carry a type,
    // unit or range mismatch against Orca's definition. The guard drops the
    // values pnp would reject so a mismatch degrades to a logged warning
    // instead of a rejected support preview.
    if (const std::string& schema = PnpBackend::get().schema_json(); !schema.empty()) {
        const nlohmann::json doc = nlohmann::json::parse(schema, nullptr, false);
        if (!doc.is_discarded())
            PnpConfigTranslator::apply_schema_guard(translated.json, doc, translated.warnings);
    }
    // The overlay is only meaningful with supports on; the user is standing in
    // the support-painting gizmo, so force it rather than inherit the preset.
    // export_plate_3mf_for_pnp merges this into the 3MF sidecar, which
    // pnp_cli support-preview reads (no separate --config file).
    translated.json["enable_support"] = true;

    std::string export_error;
    if (!export_plate_3mf_for_pnp(plate_idx, model_path, translated.json, &export_error)) {
        BOOST_LOG_TRIVIAL(error) << __FUNCTION__ << ": 3MF export failed: " << export_error;
        boost::filesystem::remove_all(dir, ec);
        return;
    }

    double layer_height = 0.2;
    if (full_config.option<ConfigOptionFloat>("layer_height"))
        layer_height = full_config.opt_float("layer_height");

    // Capture the family the overlay's config selects, so the tint matches
    // the mesh even if the user changes support_type while the run is in
    // flight. support_type is an enum option, so opt_string() would throw;
    // serialize() yields the enum key ("stTreeAuto", ...).
    PnpSupportFamily family = PnpSupportFamily::Traditional;
    if (const ConfigOption *opt = full_config.option("support_type"); opt != nullptr)
        family = pnp_support_family_from_type(opt->serialize());
    m_preview_family = family;

    if (m_thread.joinable()) {
        m_preview_cancel = true;
        m_thread.join();
    }
    m_preview_cancel = false;

    {
        std::unique_lock<std::mutex> lck(m_mutex);
        m_edit_state            = state_generating;
        m_preview_result_pending = false;
        m_preview_error.clear();
    }

    m_thread = boost::thread([this, dir, model_path, layer_height]() {
        PnpSupportPreviewRun run = run_support_preview(model_path, layer_height, m_preview_cancel);
        {
            std::unique_lock<std::mutex> lck(m_mutex);
            m_preview_meshes          = std::move(run.meshes);
            m_preview_error           = run.error;
            m_preview_expolygon_count = run.expolygon_count;
            m_preview_result_pending  = true;
        }
        boost::system::error_code cleanup_ec;
        boost::filesystem::remove_all(dir, cleanup_ec);
        wxGetApp().plater()->CallAfter([]() { wxGetApp().plater()->get_current_canvas3D()->set_as_dirty(); });
    });
}

// PNP fork: pick up a finished worker result. UI thread only (touches GL).
void GLGizmoFdmSupports::consume_support_preview()
{
    PnpSupportPreviewMeshes meshes;
    std::string             error;
    size_t                  expolygons = 0;
    {
        std::unique_lock<std::mutex> lck(m_mutex);
        if (!m_preview_result_pending)
            return;
        m_preview_result_pending = false;
        meshes     = std::move(m_preview_meshes);
        error      = m_preview_error;
        expolygons = m_preview_expolygon_count;
        m_preview_meshes = PnpSupportPreviewMeshes();
        m_edit_state   = state_ready;
    }

    if (!error.empty()) {
        BOOST_LOG_TRIVIAL(error) << __FUNCTION__ << ": " << error;
        wxGetApp().plater()->get_notification_manager()->push_notification(
            NotificationType::CustomNotification, NotificationManager::NotificationLevel::WarningNotificationLevel,
            _u8L("Support preview failed: ") + error);
        return;
    }

    clear_overlay_volumes();
    m_preview_stale = false;

    // A run that legitimately finds nothing to support leaves no overlay; say
    // so rather than let the user read an empty screen as a failure.
    if (expolygons == 0 || meshes.empty()) {
        BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ": no support geometry for this object";
        wxGetApp().plater()->get_notification_manager()->push_notification(
            NotificationType::CustomNotification, NotificationManager::NotificationLevel::RegularNotificationLevel,
            _u8L("Support preview: this object needs no supports."));
        return;
    }

    // No instance transform, matching the pre-F13 volume: that one was built
    // from print-coordinate extrusions offset by m_print_instance.shift and
    // rendered with identity. pnp's document comes out of the plate-local 3MF
    // export with instance transforms already applied, so it lands in the same
    // space — setting a transform here would apply them twice.
    //
    // Body colour follows the selected family (tree green, traditional blue);
    // the interface band is a constant orange so it reads as one concept
    // across families.
    // Build one GLVolume per named overlay bucket. Support body keeps the
    // family tint; interface keeps its constant orange; module overlay
    // buckets use their declared preview-ir RGB color. Fall back to the
    // legacy body/interface meshes when a caller populated only those.
    std::vector<PnpOverlayMeshBucket> buckets = meshes.buckets;
    if (buckets.empty()) {
        if (!meshes.body.empty()) {
            PnpOverlayMeshBucket b;
            b.name = "support-body";
            b.rgb = { 0, 255, 0 };
            b.mesh = meshes.body;
            buckets.push_back(std::move(b));
        }
        if (!meshes.interface_mesh.empty()) {
            PnpOverlayMeshBucket b;
            b.name = "support-interface";
            b.rgb = { 230, 128, 0 };
            b.mesh = meshes.interface_mesh;
            buckets.push_back(std::move(b));
        }
    }
    for (PnpOverlayMeshBucket &bucket : buckets) {
        if (bucket.mesh.empty())
            continue;
        float r = bucket.rgb[0] / 255.f;
        float g = bucket.rgb[1] / 255.f;
        float b = bucket.rgb[2] / 255.f;
        float a = 0.7f;
        if (bucket.name == "support-body") {
            const bool tree = (m_preview_family == PnpSupportFamily::Tree);
            r = 0.f; g = tree ? 0.7f : 0.5f; b = tree ? 0.f : 0.8f; a = 0.7f;
        } else if (bucket.name == "support-interface") {
            r = 0.9f; g = 0.5f; b = 0.f; a = 0.8f;
        }
        GLVolume *volume = new GLVolume(r, g, b, a);
        volume->force_native_color = true;
        volume->model.init_from(bucket.mesh);
        m_overlay_volumes.push_back(volume);
        m_overlay_bucket_names.push_back(bucket.name);
        m_overlay_bucket_visible.push_back(bucket.visible ? 1 : 0);
    }

    // Record the facet timestamps this overlay was built from, so
    // need_regenerate_support_volumes() only calls it stale once the user
    // paints again.
    const ModelObject *mo = m_c->selection_info()->model_object();
    int                volume_id = -1;
    for (const ModelVolume *mv : mo->volumes) {
        if (!mv->is_model_part())
            continue;
        ++volume_id;
        if (volume_id < int(m_volume_timestamps.size()))
            m_volume_timestamps[volume_id] = mv->supported_facets.timestamp();
    }

    m_volume_ready = true;
    m_volume_valid = true;
    if (m_print_instance.print_object)
        m_object_id = m_print_instance.print_object->id().id;
}

void GLGizmoFdmSupports::run_thread()
{
    // PNP fork (F13): support-preview generation removed (native pipeline gone).
    // Retained as an empty stub; update_support_volumes() no longer spawns it.
}

void GLGizmoFdmSupports::generate_support_volume()
{
    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",before finalize_geometry";

    std::unique_lock<std::mutex> lck(m_mutex);
    m_volume_ready = true;
    m_volume_valid = true;
    m_object_id = m_print_instance.print_object->id().id;
    lck.unlock();

    BOOST_LOG_TRIVIAL(info) << __FUNCTION__ << ",finished finalize_geometry";
}

} // namespace Slic3r::GUI
