#include "ipc/local_sentence_translator.h"
#include <Windows.h>

#include <TlHelp32.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <random>
#include <stdexcept>

namespace {
DWORD WorkerPid() {
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    return 0;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  DWORD pid = 0;
  for (BOOL more = Process32FirstW(snapshot, &entry); more;
       more = Process32NextW(snapshot, &entry)) {
    if (entry.th32ParentProcessID == GetCurrentProcessId() &&
        _wcsicmp(entry.szExeFile, L"node.exe") == 0) {
      pid = entry.th32ProcessID;
      break;
    }
  }
  CloseHandle(snapshot);
  return pid;
}

using Clock = std::chrono::steady_clock;

DWORD WaitForWorker(bool present) {
  const auto deadline = Clock::now() + std::chrono::seconds(8);
  DWORD pid;
  do {
    pid = WorkerPid();
    if ((pid != 0) == present)
      return pid;
    Sleep(50);
  } while (Clock::now() < deadline);
  return pid;
}

std::wstring Translate(PlayChat::LocalSentenceTranslator &translator,
                       PlayChat::SentenceRequest request) {
  using Result = std::pair<PlayChat::SentenceRequest, std::wstring>;
  auto promise = std::make_shared<std::promise<Result>>();
  auto future = promise->get_future();
  if (!translator.start(request,
                        [promise](auto completed, auto english) {
                          promise->set_value(
                              {std::move(completed), std::move(english)});
                        }) ||
      future.wait_for(std::chrono::seconds(20)) != std::future_status::ready)
    throw std::runtime_error("request did not complete");
  auto result = future.get();
  if (result.first.id != request.id || result.first.source != request.source ||
      !PlayChat::IsEnglishResult(result.second))
    throw std::runtime_error("reply did not match the request");
  return result.second;
}

void Require(bool value, const char *message) {
  if (!value)
    throw std::runtime_error(message);
}
void TestSupersededRequest(bool reuse_worker) {
  using namespace std::chrono_literals;
  PlayChat::LocalSentenceTranslator translator;
  PlayChat::SentenceDraft draft;
  draft.activate({10, 20});
  if (reuse_worker)
    std::ofstream("translator/release-mode").close();
  Require(draft.append(L"等我开雾"), "could not stage first draft");
  const auto first = *draft.begin(0);
  auto old_callback = std::make_shared<std::atomic<bool>>(false);
  Require(translator.start(first, [old_callback](auto, auto) {
    *old_callback = true;
  }), "could not start first request");

  const auto wait_for_marker = Clock::now() + 8s;
  const auto marker = std::filesystem::path(L"translator/slow-request-started");
  while (!std::filesystem::exists(marker) && Clock::now() < wait_for_marker)
    Sleep(10);
  Require(std::filesystem::exists(marker), "old request never reached node");
  const auto first_worker = WorkerPid();

  Require(draft.append(L"，先别开"), "could not edit the pending draft");
  const auto second = *draft.begin(10);
  std::future<void> release;
  if (reuse_worker) {
    release = std::async(std::launch::async, [] {
      Sleep(40);
      std::ofstream("translator/old-request-can-finish").close();
    });
  }
  const auto start = Clock::now();
  const auto english = Translate(translator, second);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
  Require(elapsed < 5s, "new request waited for the old inference timeout");
  Require(english == L"Wait for me. Don't engage yet.", "unexpected reply");
  Require(first_worker && WorkerPid() &&
              (WorkerPid() == first_worker) == reuse_worker,
          reuse_worker ? "nearly finished request forced a cold restart"
                       : "blocked process was reused");
  Require(!*old_callback, "stale inference reached the completion callback");
  Require(draft.complete(second, english, 20) && draft.committed(second),
          "could not commit the revised draft");
  std::printf("PASS: %s; revised draft translated in %lld ms\n",
              reuse_worker ? "warm worker reused" : "blocked worker replaced",
              static_cast<long long>(elapsed.count()));
}

void CompareColdStarts() {
  const std::filesystem::path folder(L"translator");
  Require(std::filesystem::is_regular_file(folder / L"benchmark-scratch"),
          "cold benchmark requires a disposable translator directory");
  constexpr std::array<std::wstring_view, 6> phrases{
      L"我绕后，你们等我先手。", L"线进塔再撤，我去布眼。",
      L"他们来抓我你们就去打盾。", L"我在上路缺视野，你们过河小心。",
      L"你们先走，我可以用推推脱身。", L"这把配合挺好的，谢谢。",
  };
  constexpr int durations[]{800, 2000, 5000};
  std::array<std::pair<int, size_t>, std::size(durations) * phrases.size()> runs{};
  size_t slot = 0;
  for (const auto duration : durations)
    for (size_t offset = 0; offset < phrases.size(); ++offset)
      runs[slot++] = {duration, offset};
  std::mt19937 random(37);
  std::shuffle(runs.begin(), runs.end(), random);
  bool candidate_first = false;
  for (const auto &[typing_ms, offset] : runs) {
    std::array<std::wstring, phrases.size()> baseline;
    for (const bool candidate : {candidate_first, !candidate_first}) {
      std::filesystem::copy_file(
          folder / (candidate ? L"candidate.mjs" : L"beta5.mjs"),
          folder / L"worker.mjs", std::filesystem::copy_options::overwrite_existing);
      PlayChat::LocalSentenceTranslator translator;
      const auto began_typing = Clock::now();
      translator.prewarm();
      std::this_thread::sleep_until(began_typing + std::chrono::milliseconds(typing_ms));
      std::array<long long, phrases.size()> elapsed{};
      std::array<std::wstring, phrases.size()> replies;
      for (size_t i = 0; i < phrases.size(); ++i) {
        PlayChat::SentenceRequest request{
            i + 1, {10, 20}, 1, GetTickCount64(),
            std::wstring(phrases[(i + offset) % phrases.size()]),
        };
        const auto enter = Clock::now();
        replies[i] = Translate(translator, request);
        elapsed[i] = std::chrono::duration_cast<std::chrono::microseconds>(
                         Clock::now() - enter).count();
      }
      std::printf("COLD_RESULT %d %zu %s", typing_ms, offset,
                  candidate ? "candidate" : "beta5");
      for (const auto microseconds : elapsed)
        std::printf(" %lld", microseconds);
      std::puts("");
      std::fflush(stdout);
      translator.stop();
      Require(WaitForWorker(false) == 0, "old benchmark worker survived");
      if (candidate == candidate_first)
        baseline = std::move(replies);
      else
        Require(baseline == replies, "paired same-model outputs diverged");
    }
    candidate_first = !candidate_first;
  }
  std::puts("PASS: 108 paired V4 replies were identical");
}

} // namespace

int main(int argc, char **argv) {
  try {
    if (argc == 2) {
      const std::string mode(argv[1]);
      if (mode == "--compare-cold") {
        CompareColdStarts();
        return 0;
      }
      if (mode == "--supersession" || mode == "--supersession-warm") {
        TestSupersededRequest(mode == "--supersession-warm");
        return 0;
      }
    }
    PlayChat::SentenceDraft draft;
    draft.activate({10, 20});
    draft.append(L"我没大招，先别打肉山。");
    auto request = *draft.begin(0);
    PlayChat::LocalSentenceTranslator translator(std::chrono::seconds(3));
    const auto cold_start = Clock::now();
    const auto original = Translate(translator, request);
    const auto cold_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             Clock::now() - cold_start)
                             .count();
    const DWORD worker = WorkerPid();
    Require(worker != 0, "worker exited after the first translation");
    Require(draft.complete(request, original, 100) && draft.committed(request),
            "could not commit first draft");
    draft.append(L"我有买活，开雾抓敌法。");
    auto next = *draft.begin(0);
    const auto warm_start = Clock::now();
    Require(Translate(translator, next) != original,
            "second request returned the previous translation");
    const auto warm_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             Clock::now() - warm_start)
                             .count();
    Require(WorkerPid() == worker, "second request launched another process");
    std::printf("PASS: two real V4 translations use the same process (cold "
                "%lld ms, reused %lld ms)\n",
                static_cast<long long>(cold_ms),
                static_cast<long long>(warm_ms));
    Require(WaitForWorker(false) == 0, "idle model did not exit");

    translator.prewarm();
    const DWORD prewarmed = WaitForWorker(true);
    Require(prewarmed != 0 && prewarmed != worker,
            "prewarm did not start a new idle worker");
    Require(Translate(translator, request) == original &&
                WorkerPid() == prewarmed,
            "first real request did not use the prewarmed worker or changed "
            "the translation");
    const HANDLE child =
        OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, prewarmed);
    Require(child != nullptr, "cannot open the test's own model process");
    const bool killed = TerminateProcess(child, 2) &&
                        WaitForSingleObject(child, 3000) == WAIT_OBJECT_0;
    CloseHandle(child);
    Require(killed, "could not terminate the test's own model process");
    Require(Translate(translator, request) == original &&
                WorkerPid() != prewarmed,
            "could not recreate the worker after an unexpected exit");
    translator.stop();
    Require(WaitForWorker(false) == 0, "worker survived stop");
    std::puts("PASS: idle release, prewarm reuse, crash recovery and shutdown");
    return 0;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
