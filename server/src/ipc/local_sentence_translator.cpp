#include "local_sentence_translator.h"
#include <Windows.h>
#include <filesystem>
#include <memory>
#include <system_error>
#include <string>
#include <vector>

namespace
{
struct Handle
{
    HANDLE value = nullptr;
    ~Handle()
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};

std::string Hex(const std::wstring &text)
{
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0)
        return {};
    std::string bytes(length, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), bytes.data(), length,
                        nullptr, nullptr);
    constexpr char alphabet[] = "0123456789abcdef";
    std::string result;
    for (const auto ch : bytes)
    {
        result += alphabet[static_cast<unsigned char>(ch) >> 4];
        result += alphabet[static_cast<unsigned char>(ch) & 15];
    }
    return result;
}

std::wstring Unhex(const std::string &hex)
{
    if (hex.empty() || hex.size() % 2 || hex.size() > 32768)
        return {};
    auto digit = [](char ch) {
        return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
    };
    std::string bytes;
    for (std::size_t i = 0; i < hex.size(); i += 2)
    {
        const int a = digit(hex[i]), b = digit(hex[i + 1]);
        if (a < 0 || b < 0)
            return {};
        bytes += static_cast<char>((a << 4) | b);
    }
    const int length =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring text(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), text.data(),
                        length);
    return text;
}

constexpr std::uint64_t kRequestTimeoutMs = 15000;
constexpr std::uint64_t kSupersededDrainMs = 150;

class WorkerProcess
{
  public:
    bool open(bool prewarm)
    {
        std::vector<wchar_t> module(32768);
        const DWORD length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
        if (!length || length >= module.size())
            return false;
        const auto root = std::filesystem::path(std::wstring(module.data(), length)).parent_path() / L"translator";
        const auto executable = root / L"runtime" / L"node.exe";
        const auto script = root / L"worker.mjs";
        auto command = L"\"" + executable.wstring() + L"\" --v8-pool-size=1 --max-old-space-size=384 --no-addons \"" +
                       script.wstring() + L"\"";
        if (prewarm)
            command += L" --prewarm";
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        Handle child_input, child_output, errors;
        if (!CreatePipe(&child_input.value, &input.value, &security, 0) ||
            !CreatePipe(&output.value, &child_output.value, &security, 0))
            return false;
        if (!SetHandleInformation(input.value, HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(output.value, HANDLE_FLAG_INHERIT, 0))
            return false;
        errors.value = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING,
                                   0, nullptr);
        job.value = CreateJobObjectW(nullptr, nullptr);
        if (!job.value)
            return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return false;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = child_input.value;
        startup.hStdOutput = child_output.value;
        startup.hStdError = errors.value;
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, root.c_str(), &startup, &info))
            return false;
        process.value = info.hProcess;
        Handle primary_thread;
        primary_thread.value = info.hThread;
        if (!AssignProcessToJobObject(job.value, process.value))
        {
            TerminateProcess(process.value, 2);
            return false;
        }
        return ResumeThread(primary_thread.value) != DWORD(-1);
    }

    bool alive() const
    {
        return process.value && WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT;
    }

    template <typename Cancelled> std::optional<std::string> read_line(std::uint64_t deadline, Cancelled cancelled)
    {
        while (!cancelled() && GetTickCount64() < deadline)
        {
            const auto end = pending_.find('\n');
            if (end != std::string::npos)
            {
                auto line = pending_.substr(0, end);
                pending_.erase(0, end + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                return line;
            }
            DWORD available = 0;
            if (!PeekNamedPipe(output.value, nullptr, 0, nullptr, &available, nullptr))
                break;
            if (!available)
            {
                if (WaitForSingleObject(process.value, 10) != WAIT_TIMEOUT)
                    break;
                continue;
            }
            char buffer[2048];
            DWORD count = 0;
            if (!ReadFile(output.value, buffer, (std::min)(available, DWORD(sizeof(buffer))), &count, nullptr))
                break;
            pending_.append(buffer, count);
            if (pending_.size() > 32768)
                break;
        }
        return std::nullopt;
    }

    template <typename Cancelled>
    std::wstring translate(const PlayChat::SentenceRequest &request, std::uint64_t deadline, Cancelled cancelled)
    {
        if (cancelled() || GetTickCount64() >= deadline)
            return {};
        const auto id = std::to_string(request.id);
        const auto source = Hex(request.source);
        const auto packet = "TRANSLATE\t" + id + "\t" + source + "\n";
        DWORD written = 0;
        if (!WriteFile(input.value, packet.data(), static_cast<DWORD>(packet.size()), &written, nullptr) ||
            written != packet.size())
            return {};
        const auto line = read_line(deadline, cancelled);
        const auto prefix = "RESULT\t" + id + "\t" + source + "\t";
        if (!line || line->compare(0, prefix.size(), prefix) != 0)
            return {};
        auto result = Unhex(line->substr(prefix.size()));
        return PlayChat::IsEnglishResult(result) ? result : std::wstring{};
    }

  private:
    Handle input, output, process, job;
    std::string pending_;
};
} // namespace

namespace PlayChat
{
LocalSentenceTranslator::~LocalSentenceTranslator()
{
    stop();
}

bool LocalSentenceTranslator::ensure_thread()
{
    // Caller holds mutex_. Start only when there is work to do.
    if (thread_.joinable())
        return true;
    try
    {
        thread_ = std::thread(&LocalSentenceTranslator::run, this);
        return true;
    }
    catch (const std::system_error &)
    {
        return false;
    }
}

void LocalSentenceTranslator::prewarm()
{
    std::lock_guard lock(mutex_);
    if (!stopping_ && !busy_ && ensure_thread())
    {
        prewarm_requested_ = true;
        changed_.notify_one();
    }
}

bool LocalSentenceTranslator::start(SentenceRequest request, Completion completion)
{
    std::lock_guard lock(mutex_);
    if (stopping_ || !ensure_thread())
        return false;
    pending_.emplace(Work{std::move(request), std::move(completion), GetTickCount64() + kRequestTimeoutMs,
                           ++generation_});
    busy_ = true;
    changed_.notify_one();
    return true;
}

void LocalSentenceTranslator::stop()
{
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        changed_.notify_one();
    }
    if (thread_.joinable())
        thread_.join();
}

void LocalSentenceTranslator::run()
{
    using Clock = std::chrono::steady_clock;
    std::unique_ptr<WorkerProcess> process;
    auto idle_deadline = Clock::now();
    std::unique_lock lock(mutex_);
    while (!stopping_)
    {
        const auto work_available = [this] { return stopping_ || pending_ || prewarm_requested_; };
        if (process && !changed_.wait_until(lock, idle_deadline, work_available))
            process.reset();
        if (!process)
            changed_.wait(lock, work_available);
        if (stopping_)
            break;

        auto work = std::move(pending_);
        pending_.reset();
        prewarm_requested_ = false;
        lock.unlock();

        // Keep at most one queued request. A blocked old decoder must release its process
        // before the latest draft is sent. Background prewarm can serve the first request.
        const auto cancelled = [this, &work] { return stopping_ || (work && work->generation != generation_); };
        if (!cancelled() && (!process || !process->alive()))
        {
            process = std::make_unique<WorkerProcess>();
            const auto deadline = work ? work->deadline : GetTickCount64() + kRequestTimeoutMs;
            if (!process->open(!work) || process->read_line(deadline, cancelled) != "READY\t1")
                process.reset();
        }

        std::wstring english;
        if (work && process && !cancelled())
        {
            std::optional<std::uint64_t> superseded_at;
            const auto abandon_reply = [this, &cancelled, &superseded_at] {
                if (stopping_)
                    return true;
                if (!cancelled())
                    return false;
                // Drain an almost-finished reply to keep the decoder warm for the new draft.
                // Repeated replacements do not extend this window.
                const auto now = GetTickCount64();
                if (!superseded_at)
                    superseded_at = now;
                return now - *superseded_at >= kSupersededDrainMs;
            };
            english = process->translate(work->request, work->deadline, abandon_reply);
            if (english.empty())
                process.reset();
        }
        idle_deadline = Clock::now() + idle_timeout_;

        lock.lock();
        if (work)
        {
            busy_ = pending_.has_value();
            const bool completed = !cancelled();
            lock.unlock();
            if (completed)
                work->completion(std::move(work->request), std::move(english));
            lock.lock();
        }
    }
}
} // namespace PlayChat
