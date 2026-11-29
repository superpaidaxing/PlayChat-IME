#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include "engine/contracts/sentence_translation.h"

namespace PlayChat
{
// Owns one bounded inference process. Callback only enqueues a Server task; it never touches TSF/UI.
class LocalSentenceTranslator
{
  public:
    using Completion = std::function<void(SentenceRequest, std::wstring)>;
    explicit LocalSentenceTranslator(std::chrono::milliseconds idle_timeout = std::chrono::seconds(30))
        : idle_timeout_(idle_timeout)
    {
    }
    ~LocalSentenceTranslator();
    void prewarm();
    // The caller invalidates the prior draft before submitting a replacement.
    bool start(SentenceRequest request, Completion completion);
    void stop();

  private:
    struct Work
    {
        SentenceRequest request;
        Completion completion;
        std::uint64_t deadline;
        std::uint64_t generation;
    };
    bool ensure_thread();
    void run();

    const std::chrono::milliseconds idle_timeout_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::thread thread_;
    std::optional<Work> pending_;
    bool prewarm_requested_ = false;
    bool busy_ = false;
    std::atomic<std::uint64_t> generation_{0};
    std::atomic<bool> stopping_{false};
};
} // namespace PlayChat
