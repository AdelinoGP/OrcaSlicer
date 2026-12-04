#include "PnpScadRunner.hpp"

#include "libslic3r/Semver.hpp"

#include <boost/filesystem.hpp>
#include <boost/nowide/convert.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace Slic3r {
namespace GUI {

namespace {

constexpr size_t MAX_STDOUT_BYTES = 16 * 1024 * 1024;
constexpr size_t MAX_STDERR_BYTES = 1 * 1024 * 1024;

std::string format_double_c_locale(double v)
{
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::setprecision(15) << v;
    return oss.str();
}

bool check_scad_schema_major(const nlohmann::json &doc, std::string &version_out, PnpScadError &err_out)
{
    if (!doc.is_object() || !doc.contains("schema_version") || !doc["schema_version"].is_string()) {
        err_out.code    = "SCAD_PROTOCOL_ERROR";
        err_out.kind    = "protocol_error";
        err_out.message = "pnp_cli SCAD response is missing a string `schema_version` field.";
        return false;
    }
    version_out = doc["schema_version"].get<std::string>();
    boost::optional<Semver> ver = Semver::parse(version_out);
    if (!ver) {
        err_out.code    = "SCAD_PROTOCOL_ERROR";
        err_out.kind    = "protocol_error";
        err_out.message = "pnp_cli SCAD response reported an invalid schema_version \"" + version_out + "\".";
        return false;
    }
    if (static_cast<int>(ver->maj()) != PnpScadRunner::SUPPORTED_SCAD_SCHEMA_MAJOR) {
        err_out.code    = "SCAD_SCHEMA_MISMATCH";
        err_out.kind    = "protocol_error";
        err_out.message = "pnp_cli SCAD schema_version " + version_out +
                          " is incompatible with supported major version " +
                          std::to_string(PnpScadRunner::SUPPORTED_SCAD_SCHEMA_MAJOR) + ".";
        return false;
    }
    return true;
}

std::vector<PnpScadDiagnostic> parse_diagnostics(const nlohmann::json &doc)
{
    std::vector<PnpScadDiagnostic> out;
    if (!doc.contains("diagnostics") || !doc["diagnostics"].is_array())
        return out;
    for (const auto &item : doc["diagnostics"]) {
        if (!item.is_object())
            continue;
        PnpScadDiagnostic d;
        if (item.contains("stage") && item["stage"].is_string())
            d.stage = item["stage"].get<std::string>();
        if (item.contains("class") && item["class"].is_string())
            d.diag_class = item["class"].get<std::string>();
        if (item.contains("code") && item["code"].is_string())
            d.code = item["code"].get<std::string>();
        if (item.contains("message") && item["message"].is_string())
            d.message = item["message"].get<std::string>();
        if (item.contains("span") && item["span"].is_object()) {
            const auto &sp = item["span"];
            if (sp.contains("start") && sp["start"].is_number_unsigned() &&
                sp.contains("end") && sp["end"].is_number_unsigned()) {
                d.span = PnpScadSpan { sp["start"].get<size_t>(), sp["end"].get<size_t>() };
            }
        }
        out.push_back(std::move(d));
    }
    return out;
}

std::optional<PnpScadError> parse_error(const nlohmann::json &doc)
{
    if (!doc.contains("error") || !doc["error"].is_object())
        return std::nullopt;
    const auto &e = doc["error"];
    PnpScadError err;
    if (e.contains("code") && e["code"].is_string())
        err.code = e["code"].get<std::string>();
    if (e.contains("kind") && e["kind"].is_string())
        err.kind = e["kind"].get<std::string>();
    if (e.contains("parameter") && e["parameter"].is_string())
        err.parameter = e["parameter"].get<std::string>();
    if (e.contains("message") && e["message"].is_string())
        err.message = e["message"].get<std::string>();
    return err;
}

PnpScadParamValue parse_untagged_value(const nlohmann::json &val)
{
    PnpScadParamValue out;
    if (val.is_boolean()) {
        out.type     = PnpScadParamValue::Type::Bool;
        out.bool_val = val.get<bool>();
    } else if (val.is_number()) {
        out.type       = PnpScadParamValue::Type::Number;
        out.number_val = val.get<double>();
    } else if (val.is_string()) {
        out.type     = PnpScadParamValue::Type::Text;
        out.text_val = val.get<std::string>();
    } else if (val.is_array()) {
        out.type = PnpScadParamValue::Type::Vector;
        for (const auto &elem : val) {
            if (elem.is_number())
                out.vector_val.push_back(elem.get<double>());
        }
    }
    return out;
}

PnpScadParamValue parse_typed_value(const std::string &type_str, const nlohmann::json &val)
{
    PnpScadParamValue out;
    if (type_str == "bool") {
        out.type     = PnpScadParamValue::Type::Bool;
        out.bool_val = val.is_boolean() ? val.get<bool>() : false;
    } else if (type_str == "text" || type_str == "string") {
        out.type     = PnpScadParamValue::Type::Text;
        out.text_val = val.is_string() ? val.get<std::string>() : std::string();
    } else if (type_str == "vector") {
        out.type = PnpScadParamValue::Type::Vector;
        if (val.is_array()) {
            for (const auto &elem : val) {
                if (elem.is_number())
                    out.vector_val.push_back(elem.get<double>());
            }
        }
    } else {
        out.type       = PnpScadParamValue::Type::Number;
        out.number_val = val.is_number() ? val.get<double>() : 0.0;
    }
    return out;
}

PnpScadParamControl parse_control(const nlohmann::json &ctrl)
{
    PnpScadParamControl out;
    if (!ctrl.is_object() || !ctrl.contains("kind") || !ctrl["kind"].is_string())
        return out;
    const std::string kind = ctrl["kind"].get<std::string>();
    if (kind == "slider") {
        out.kind = PnpScadParamControl::Kind::Slider;
        if (ctrl.contains("min") && ctrl["min"].is_number())
            out.min_value = ctrl["min"].get<double>();
        if (ctrl.contains("step") && ctrl["step"].is_number())
            out.step_value = ctrl["step"].get<double>();
        if (ctrl.contains("max") && ctrl["max"].is_number())
            out.max_value = ctrl["max"].get<double>();
    } else if (kind == "checkbox") {
        out.kind = PnpScadParamControl::Kind::Checkbox;
    } else if (kind == "text") {
        out.kind = PnpScadParamControl::Kind::Text;
        if (ctrl.contains("max_length") && ctrl["max_length"].is_number_unsigned())
            out.max_length = ctrl["max_length"].get<uint32_t>();
    } else if (kind == "dropdown") {
        out.kind = PnpScadParamControl::Kind::Dropdown;
        if (ctrl.contains("choices") && ctrl["choices"].is_array()) {
            for (const auto &ch : ctrl["choices"]) {
                if (!ch.is_object())
                    continue;
                PnpScadDropdownChoice choice;
                if (ch.contains("value"))
                    choice.value = parse_untagged_value(ch["value"]);
                if (ch.contains("label") && ch["label"].is_string())
                    choice.label = ch["label"].get<std::string>();
                out.choices.push_back(std::move(choice));
            }
        }
    } else if (kind == "vector") {
        out.kind = PnpScadParamControl::Kind::Vector;
        if (ctrl.contains("length") && ctrl["length"].is_number_unsigned())
            out.vector_length = ctrl["length"].get<size_t>();
    } else {
        out.kind = PnpScadParamControl::Kind::Number;
    }
    return out;
}

#ifdef _WIN32

std::wstring quote_win32_arg(const std::wstring &arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;
    std::wstring out;
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

void read_win32_pipe(HANDLE h, std::string &dst, size_t max_bytes)
{
    char  buf[8192];
    DWORD nread = 0;
    while (::ReadFile(h, buf, sizeof(buf), &nread, nullptr) && nread > 0) {
        if (dst.size() < max_bytes) {
            size_t to_append = std::min<size_t>(nread, max_bytes - dst.size());
            dst.append(buf, to_append);
        }
    }
}

void write_win32_pipe(HANDLE h, const std::string &src)
{
    size_t offset = 0;
    while (offset < src.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(src.size() - offset, 65536));
        DWORD written = 0;
        if (!::WriteFile(h, src.data() + offset, chunk, &written, nullptr) || written == 0)
            break;
        offset += written;
    }
}

std::string win32_error_message(DWORD err)
{
    std::ostringstream oss;
    oss << "Win32 error " << err;
    return oss.str();
}

#else

void read_posix_fd(int fd, std::string &dst, size_t max_bytes)
{
    char buf[8192];
    for (;;) {
        ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            if (dst.size() < max_bytes) {
                size_t to_append = std::min<size_t>(static_cast<size_t>(n), max_bytes - dst.size());
                dst.append(buf, to_append);
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

void write_posix_fd(int fd, const std::string &src)
{
    size_t offset = 0;
    while (offset < src.size()) {
        ssize_t n = ::write(fd, src.data() + offset, src.size() - offset);
        if (n > 0) {
            offset += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

#endif

} // anonymous namespace

PnpScadRunner::PnpScadRunner(boost::filesystem::path cli_path)
    : m_cli_path(std::move(cli_path))
{
}

PnpScadRunner::ProcessResult PnpScadRunner::run_process_supervised(
    const boost::filesystem::path  &executable,
    const std::vector<std::string> &args,
    const std::string              *stdin_data,
    const std::atomic<bool>        *cancel_token,
    int                             timeout_ms)
{
    ProcessResult res;
    if (cancel_token != nullptr && cancel_token->load(std::memory_order_relaxed)) {
        res.cancelled = true;
        return res;
    }

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa {};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdin_read  = nullptr, stdin_write  = nullptr;
    HANDLE stdout_read = nullptr, stdout_write = nullptr;
    HANDLE stderr_read = nullptr, stderr_write = nullptr;

    auto close_handle = [](HANDLE &h) {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h);
            h = nullptr;
        }
    };

    if (!::CreatePipe(&stdin_read, &stdin_write, &sa, 0) ||
        !::CreatePipe(&stdout_read, &stdout_write, &sa, 0) ||
        !::CreatePipe(&stderr_read, &stderr_write, &sa, 0)) {
        res.spawn_error = "CreatePipe failed: " + win32_error_message(::GetLastError());
        close_handle(stdin_read);
        close_handle(stdin_write);
        close_handle(stdout_read);
        close_handle(stdout_write);
        close_handle(stderr_read);
        close_handle(stderr_write);
        return res;
    }

    // Ensure the parent ends of the pipes are never inherited by the child.
    ::SetHandleInformation(stdin_write, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(stderr_read, HANDLE_FLAG_INHERIT, 0);

    std::wstring exe_w = boost::nowide::widen(executable.string());
    std::wstring cmdline = quote_win32_arg(exe_w);
    for (const std::string &a : args) {
        cmdline.push_back(L' ');
        cmdline.append(quote_win32_arg(boost::nowide::widen(a)));
    }
    std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
    cmd_buf.push_back(L'\0');

    STARTUPINFOW si {};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = stdin_read;
    si.hStdOutput = stdout_write;
    si.hStdError  = stderr_write;

    PROCESS_INFORMATION pi {};
    // Create suspended so the child joins a per-call Job Object before executing
    // any code or spawning grandchildren.
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    if (!::CreateProcessW(exe_w.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &si, &pi)) {
        res.spawn_error = "CreateProcessW failed for \"" + executable.string() + "\": " +
                          win32_error_message(::GetLastError());
        close_handle(stdin_read);
        close_handle(stdin_write);
        close_handle(stdout_read);
        close_handle(stdout_write);
        close_handle(stderr_read);
        close_handle(stderr_write);
        return res;
    }

    // Close child-side pipe handles immediately in the parent.
    close_handle(stdin_read);
    close_handle(stdout_write);
    close_handle(stderr_write);

    res.spawned = true;

    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    bool   in_job = false;
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jinfo {};
        jinfo.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jinfo, sizeof(jinfo)) &&
            ::AssignProcessToJobObject(job, pi.hProcess)) {
            in_job = true;
        } else {
            close_handle(job);
        }
    }

    ::ResumeThread(pi.hThread);
    close_handle(pi.hThread);

    // Pipe stdin on a worker thread (or close immediately if no stdin payload).
    std::thread stdin_thread;
    if (stdin_data != nullptr && !stdin_data->empty()) {
        std::string payload = *stdin_data;
        HANDLE      h_in    = stdin_write;
        stdin_write         = nullptr;
        stdin_thread = std::thread([h_in, payload = std::move(payload)]() {
            write_win32_pipe(h_in, payload);
            ::CloseHandle(h_in);
        });
    } else {
        close_handle(stdin_write);
    }

    std::thread stdout_thread([stdout_read, &res]() { read_win32_pipe(stdout_read, res.stdout_data, MAX_STDOUT_BYTES); });
    std::thread stderr_thread([stderr_read, &res]() { read_win32_pipe(stderr_read, res.stderr_data, MAX_STDERR_BYTES); });

    const auto start    = std::chrono::steady_clock::now();
    const bool has_deadline = timeout_ms > 0;
    const auto deadline = start + std::chrono::milliseconds(timeout_ms);

    bool finished = false;
    while (!finished) {
        DWORD wait_ms = 20;
        if (has_deadline) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                res.timed_out = true;
                break;
            }
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            if (rem < static_cast<long long>(wait_ms))
                wait_ms = static_cast<DWORD>(std::max<long long>(1, rem));
        }

        DWORD wr = ::WaitForSingleObject(pi.hProcess, wait_ms);
        if (wr == WAIT_OBJECT_0) {
            finished = true;
            break;
        }
        if (cancel_token != nullptr && cancel_token->load(std::memory_order_relaxed)) {
            res.cancelled = true;
            break;
        }
        if (has_deadline && std::chrono::steady_clock::now() >= deadline) {
            res.timed_out = true;
            break;
        }
    }

    if (!finished) {
        if (in_job && job != nullptr)
            ::TerminateJobObject(job, 1);
        else
            ::TerminateProcess(pi.hProcess, 1);
        ::WaitForSingleObject(pi.hProcess, 5000);
    } else {
        DWORD code = 0;
        if (::GetExitCodeProcess(pi.hProcess, &code))
            res.exit_code = static_cast<int>(code);
    }

    // Closing the job object also guarantees any straggling descendants die.
    close_handle(job);
    close_handle(pi.hProcess);

    if (stdin_thread.joinable())
        stdin_thread.join();
    if (stdout_thread.joinable())
        stdout_thread.join();
    if (stderr_thread.joinable())
        stderr_thread.join();

    close_handle(stdout_read);
    close_handle(stderr_read);
    return res;
#else
    int in_pipe[2]  = { -1, -1 };
    int out_pipe[2] = { -1, -1 };
    int err_pipe[2] = { -1, -1 };
    if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
        res.spawn_error = std::string("pipe() failed: ") + std::strerror(errno);
        for (int fd : { in_pipe[0], in_pipe[1], out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1] }) {
            if (fd >= 0)
                ::close(fd);
        }
        return res;
    }

    std::vector<std::string> argv_storage;
    argv_storage.reserve(args.size() + 1);
    argv_storage.push_back(executable.string());
    for (const auto &a : args)
        argv_storage.push_back(a);
    std::vector<char *> argv;
    argv.reserve(argv_storage.size() + 1);
    for (auto &s : argv_storage)
        argv.push_back(s.data());
    argv.push_back(nullptr);

    pid_t pid = ::fork();
    if (pid < 0) {
        res.spawn_error = std::string("fork() failed: ") + std::strerror(errno);
        for (int fd : { in_pipe[0], in_pipe[1], out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1] })
            ::close(fd);
        return res;
    }
    if (pid == 0) {
        // Put child into its own process group so `kill(-pid, SIGKILL)` terminates
        // the entire process tree.
        ::setpgid(0, 0);
        ::dup2(in_pipe[0], STDIN_FILENO);
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        for (int fd : { in_pipe[0], in_pipe[1], out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1] })
            ::close(fd);
        ::execv(executable.c_str(), argv.data());
        ::_exit(127);
    }

    ::setpgid(pid, pid);
    ::close(in_pipe[0]);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    res.spawned = true;

    std::thread stdin_thread;
    if (stdin_data != nullptr && !stdin_data->empty()) {
        std::string payload = *stdin_data;
        int         fd_in   = in_pipe[1];
        in_pipe[1]          = -1;
        stdin_thread = std::thread([fd_in, payload = std::move(payload)]() {
            write_posix_fd(fd_in, payload);
            ::close(fd_in);
        });
    } else {
        ::close(in_pipe[1]);
    }

    std::thread stdout_thread([fd = out_pipe[0], &res]() { read_posix_fd(fd, res.stdout_data, MAX_STDOUT_BYTES); });
    std::thread stderr_thread([fd = err_pipe[0], &res]() { read_posix_fd(fd, res.stderr_data, MAX_STDERR_BYTES); });

    const auto start        = std::chrono::steady_clock::now();
    const bool has_deadline = timeout_ms > 0;
    const auto deadline     = start + std::chrono::milliseconds(timeout_ms);

    int  status   = 0;
    bool finished = false;
    while (!finished) {
        pid_t w = ::waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            finished = true;
            break;
        }
        if (w < 0 && errno != EINTR) {
            finished = true;
            break;
        }
        if (cancel_token != nullptr && cancel_token->load(std::memory_order_relaxed)) {
            res.cancelled = true;
            break;
        }
        if (has_deadline && std::chrono::steady_clock::now() >= deadline) {
            res.timed_out = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    if (!finished) {
        ::kill(-pid, SIGKILL);
        ::waitpid(pid, &status, 0);
    } else if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        res.exit_code = 128 + WTERMSIG(status);
    }

    if (stdin_thread.joinable())
        stdin_thread.join();
    if (stdout_thread.joinable())
        stdout_thread.join();
    if (stderr_thread.joinable())
        stderr_thread.join();

    ::close(out_pipe[0]);
    ::close(err_pipe[0]);
    return res;
#endif
}

PnpScadInspectResult PnpScadRunner::inspect(
    const PnpScadInput      &input,
    const std::atomic<bool> *cancel_token,
    int                      timeout_ms) const
{
    PnpScadInspectResult out;

    std::vector<std::string> args { "scad", "inspect", "--input" };
    if (input.use_inline_source)
        args.push_back("-");
    else
        args.push_back(input.file_path.string());

    if (!input.label.empty()) {
        args.push_back("--label");
        args.push_back(input.label);
    }

    const std::string *stdin_ptr = input.use_inline_source ? &input.source_text : nullptr;
    ProcessResult      proc      = run_process_supervised(m_cli_path, args, stdin_ptr, cancel_token, timeout_ms);
    out.exit_code                = proc.exit_code;
    out.cancelled                = proc.cancelled;
    out.timed_out                = proc.timed_out;

    if (proc.cancelled) {
        out.error = PnpScadError { "SCAD_CANCELLED", "cancelled", std::nullopt, "SCAD inspection was cancelled." };
        return out;
    }
    if (proc.timed_out) {
        out.error = PnpScadError { "SCAD_TIMEOUT", "timeout", std::nullopt,
                                   "SCAD inspection timed out after " + std::to_string(timeout_ms) + " ms." };
        return out;
    }
    if (!proc.spawned) {
        out.error = PnpScadError { "SCAD_SPAWN_FAILED", "spawn_failed", std::nullopt, proc.spawn_error };
        return out;
    }

    nlohmann::json doc = nlohmann::json::parse(proc.stdout_data, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        std::string msg = "Failed to parse JSON output from `pnp_cli scad inspect` (exit " +
                          std::to_string(proc.exit_code) + ").";
        if (!proc.stderr_data.empty())
            msg += " stderr: " + proc.stderr_data;
        out.error = PnpScadError { "SCAD_PROTOCOL_ERROR", "protocol_error", std::nullopt, std::move(msg) };
        return out;
    }

    PnpScadError schema_err;
    if (!check_scad_schema_major(doc, out.schema_version, schema_err)) {
        out.error = std::move(schema_err);
        return out;
    }

    out.ok          = doc.value("ok", false);
    out.diagnostics = parse_diagnostics(doc);
    out.error       = parse_error(doc);

    if (doc.contains("engine") && doc["engine"].is_object()) {
        const auto       &eng = doc["engine"];
        PnpScadEngineInfo info;
        if (eng.contains("name") && eng["name"].is_string())
            info.name = eng["name"].get<std::string>();
        if (eng.contains("version") && eng["version"].is_string())
            info.version = eng["version"].get<std::string>();
        if (eng.contains("revision") && eng["revision"].is_string())
            info.revision = eng["revision"].get<std::string>();
        if (eng.contains("patch_digest") && eng["patch_digest"].is_string())
            info.patch_digest = eng["patch_digest"].get<std::string>();
        if (eng.contains("backend") && eng["backend"].is_string())
            info.backend = eng["backend"].get<std::string>();
        out.engine = std::move(info);
    }

    if (doc.contains("params") && doc["params"].is_array()) {
        for (const auto &p : doc["params"]) {
            if (!p.is_object() || !p.contains("name") || !p["name"].is_string())
                continue;
            PnpScadParamSpec spec;
            spec.name = p["name"].get<std::string>();
            if (p.contains("group") && p["group"].is_string())
                spec.group = p["group"].get<std::string>();
            if (p.contains("description") && p["description"].is_string())
                spec.description = p["description"].get<std::string>();
            std::string type_str = p.value("type", std::string("number"));
            if (p.contains("default"))
                spec.default_value = parse_typed_value(type_str, p["default"]);
            if (p.contains("control"))
                spec.control = parse_control(p["control"]);
            out.params.push_back(std::move(spec));
        }
    }

    return out;
}

PnpScadEvalResult PnpScadRunner::evaluate(
    const PnpScadInput            &input,
    const PnpScadEvalOptions      &options,
    const boost::filesystem::path &output_mesh_path,
    const std::atomic<bool>       *cancel_token) const
{
    namespace fs = boost::filesystem;
    PnpScadEvalResult out;

    // Write into a unique sibling staging file first, then move into
    // `output_mesh_path` only on verified success so cancellation/timeout/error
    // never leaves a partial mesh at the caller's target path.
    static std::atomic<uint64_t> s_seq { 0 };
    const uint64_t               seq = s_seq.fetch_add(1, std::memory_order_relaxed);
    std::string                  ext = output_mesh_path.extension().string();
    fs::path                     parent = output_mesh_path.parent_path();
    fs::path                     stage_path =
        (parent.empty() ? fs::path(".") : parent) /
        ("." + output_mesh_path.stem().string() + ".pnp_scad_stage_" + std::to_string(seq) + ext);

    auto cleanup_stage = [&stage_path]() {
        boost::system::error_code ec;
        fs::remove(stage_path, ec);
    };

    std::vector<std::string> args { "scad", "eval", "--input" };
    if (input.use_inline_source)
        args.push_back("-");
    else
        args.push_back(input.file_path.string());

    args.push_back("--output");
    args.push_back(stage_path.string());

    if (!options.output_format.empty()) {
        args.push_back("--output-format");
        args.push_back(options.output_format);
    }
    if (!input.label.empty()) {
        args.push_back("--label");
        args.push_back(input.label);
    }
    for (const auto &param : options.params) {
        args.push_back("--scad-param");
        args.push_back(param.name + "=" + param.expression);
    }
    if (options.extrude_height_mm.has_value()) {
        args.push_back("--scad-extrude-height");
        args.push_back(format_double_c_locale(*options.extrude_height_mm));
    }

    const std::string *stdin_ptr = input.use_inline_source ? &input.source_text : nullptr;
    ProcessResult      proc      = run_process_supervised(m_cli_path, args, stdin_ptr, cancel_token, options.timeout_ms);
    out.exit_code                = proc.exit_code;
    out.cancelled                = proc.cancelled;
    out.timed_out                = proc.timed_out;

    if (proc.cancelled) {
        cleanup_stage();
        out.error = PnpScadError { "SCAD_CANCELLED", "cancelled", std::nullopt, "SCAD evaluation was cancelled." };
        return out;
    }
    if (proc.timed_out) {
        cleanup_stage();
        out.error = PnpScadError { "SCAD_TIMEOUT", "timeout", std::nullopt,
                                   "SCAD evaluation timed out after " + std::to_string(options.timeout_ms) + " ms." };
        return out;
    }
    if (!proc.spawned) {
        cleanup_stage();
        out.error = PnpScadError { "SCAD_SPAWN_FAILED", "spawn_failed", std::nullopt, proc.spawn_error };
        return out;
    }

    nlohmann::json doc = nlohmann::json::parse(proc.stdout_data, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        cleanup_stage();
        std::string msg = "Failed to parse JSON output from `pnp_cli scad eval` (exit " +
                          std::to_string(proc.exit_code) + ").";
        if (!proc.stderr_data.empty())
            msg += " stderr: " + proc.stderr_data;
        out.error = PnpScadError { "SCAD_PROTOCOL_ERROR", "protocol_error", std::nullopt, std::move(msg) };
        return out;
    }

    PnpScadError schema_err;
    if (!check_scad_schema_major(doc, out.schema_version, schema_err)) {
        cleanup_stage();
        out.error = std::move(schema_err);
        return out;
    }

    out.ok          = doc.value("ok", false);
    out.diagnostics = parse_diagnostics(doc);
    out.error       = parse_error(doc);

    if (!out.ok) {
        cleanup_stage();
        return out;
    }

    // Move staged mesh into caller's final destination path.
    boost::system::error_code ec;
    if (fs::exists(output_mesh_path, ec))
        fs::remove(output_mesh_path, ec);
    fs::rename(stage_path, output_mesh_path, ec);
    if (ec) {
        cleanup_stage();
        out.ok    = false;
        out.error = PnpScadError { "SCAD_IO_ERROR", "io", std::nullopt,
                                   "Failed to move evaluated mesh to \"" + output_mesh_path.string() +
                                       "\": " + ec.message() };
        return out;
    }

    out.output_path     = output_mesh_path;
    out.format          = doc.value("format", std::string());
    out.mesh_count      = doc.value("mesh_count", size_t { 0 });
    out.total_vertices  = doc.value("total_vertices", size_t { 0 });
    out.total_triangles = doc.value("total_triangles", size_t { 0 });
    return out;
}

bool PnpScadRunner::parse_scad_capability_from_schema_json(const std::string &schema_json)
{
    if (schema_json.empty())
        return false;
    nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
        return false;
    if (!doc.contains("capabilities") || !doc["capabilities"].is_object())
        return false;
    const auto &caps = doc["capabilities"];
    if (!caps.contains("scad") || !caps["scad"].is_boolean())
        return false;
    return caps["scad"].get<bool>();
}

bool PnpScadRunner::probe_scad_capability(
    const boost::filesystem::path &cli_path,
    const boost::filesystem::path &module_dir,
    std::string                   *error_out,
    int                            timeout_ms)
{
    std::vector<std::string> args { "module", "config-schema" };
    if (!module_dir.empty()) {
        args.push_back("--module-dir");
        args.push_back(module_dir.string());
    } else {
        args.push_back("--no-default-module-paths");
        args.push_back("--no-integrated-modules");
    }
    ProcessResult proc = run_process_supervised(cli_path, args, nullptr, nullptr, timeout_ms);
    if (!proc.spawned || proc.timed_out || proc.cancelled || proc.exit_code != 0) {
        if (error_out != nullptr) {
            if (!proc.spawned)
                *error_out = proc.spawn_error;
            else if (proc.timed_out)
                *error_out = "module config-schema probe timed out";
            else
                *error_out = "module config-schema exited with code " + std::to_string(proc.exit_code);
        }
        return false;
    }
    return parse_scad_capability_from_schema_json(proc.stdout_data);
}

} // namespace GUI
} // namespace Slic3r
