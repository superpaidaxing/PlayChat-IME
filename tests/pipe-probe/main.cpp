#include "ipc_negotiation.h"
#include "sentence_translation.h"
#include "uiless_page.h"
#include "voice_composition_pipe.h"
#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

class Pipe {
public:
  explicit Pipe(const wchar_t *name) {
    const auto deadline = GetTickCount64() + 15000;
    while (GetTickCount64() < deadline) {
      handle_ = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, 0, nullptr);
      if (handle_ != INVALID_HANDLE_VALUE) {
        DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
        if (SetNamedPipeHandleState(handle_, &mode, nullptr, nullptr))
          return;
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
        throw std::runtime_error("Could not configure probe pipe");
      }
      Sleep(10);
    }
    throw std::runtime_error("Server did not open its pipe within 15 seconds");
  }
  ~Pipe() {
    if (handle_ != INVALID_HANDLE_VALUE)
      CloseHandle(handle_);
  }
  Pipe(const Pipe &) = delete;
  Pipe &operator=(const Pipe &) = delete;

  template <typename T> void Write(const T &packet) {
    DWORD written = 0;
    if (!WriteFile(handle_, &packet, sizeof(packet), &written, nullptr) ||
        written != sizeof(packet))
      throw std::runtime_error("Could not write a complete probe frame");
  }

  template <typename T> bool TryRead(T &packet) {
    DWORD read = 0;
    if (ReadFile(handle_, &packet, sizeof(packet), &read, nullptr)) {
      if (read == sizeof(packet))
        return true;
      if (read != 0)
        throw std::runtime_error("Truncated probe frame");
    } else if (GetLastError() != ERROR_NO_DATA)
      throw std::runtime_error("Probe pipe disconnected before its expected reply");
    return false;
  }

  template <typename T> T Read(DWORD timeout_ms = 5000) {
    const auto deadline = GetTickCount64() + timeout_ms;
    T packet{};
    while (GetTickCount64() < deadline) {
      if (TryRead(packet))
        return packet;
      Sleep(5);
    }
    throw std::runtime_error("No expected pipe reply within " + std::to_string(timeout_ms) + " ms");
  }

private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
};

void Require(bool condition, const char *message) {
  if (!condition)
    throw std::runtime_error(message);
}

DWORD ServerTranslatorPid()
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    std::vector<DWORD> servers;
    std::vector<PROCESSENTRY32W> translators;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
    {
        if (_wcsicmp(entry.szExeFile, L"PlayChatImeServer.exe") == 0)
            servers.push_back(entry.th32ProcessID);
        if (_wcsicmp(entry.szExeFile, L"node.exe") == 0)
            translators.push_back(entry);
    }
    CloseHandle(snapshot);
    for (const auto server : servers)
        for (const auto &translator : translators)
            if (server == translator.th32ParentProcessID)
                return translator.th32ProcessID;
    return 0;
}

std::vector<std::wstring> g_candidate_spellings;

enum class SentenceMode { Candidates, None, ColdModel, WarmModel, Tactical, TeamfightGate, RoshanTrade, RevisedDraft, ResumePinyin, EscapePinyin };

void RequireDraft(const FanyImeNamedpipeDataToTsf &reply,
                  const std::wstring &source) {
  const std::wstring actual(reply.candidate_string);
  const auto expected = L"\t" + source + L"\t";
  if (reply.msg_type == FanyImeReplyType::SentenceDraft && actual == expected)
    return;
  char utf8[2048]{};
  WideCharToMultiByte(CP_UTF8, 0, actual.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
  throw std::runtime_error(std::string("Unexpected Chinese draft: ") + utf8);
}

ULONGLONG Probe(unsigned sequence, bool legacy, bool incompatible,
                bool character_set_shortcut = false,
                SentenceMode sentence = SentenceMode::None) {
  const auto client =
      (static_cast<std::uint64_t>(GetCurrentProcessId()) << 32) | sequence;
  Pipe replies(FANY_IME_TO_TSF_NAMED_PIPE);
  FanyImePipeHello endpoint{};
  endpoint.client_id = client;
  endpoint.pipe_role = FanyImePipeRole::ToTsf;
  replies.Write(endpoint);
  Require(replies.Read<FanyImeNamedpipeDataToTsf>().msg_type ==
              FanyImeReplyType::PipeReady,
          "Reply endpoint was not registered");
  Pipe workers(FANY_IME_TO_TSF_WORKER_THREAD_NAMED_PIPE);
  endpoint.pipe_role = FanyImePipeRole::ToTsfWorkerThread;
  workers.Write(endpoint);
  Require(workers.Read<FanyImeNamedpipeDataToTsfWorkerThread>().msg_type ==
              FanyImeWorkerReplyType::PipeReady,
          "Worker endpoint was not registered");

  Pipe main(FANY_IME_NAMED_PIPE);
  auto hello = FanyImeProtocol::Hello(
      client, sequence,
      FanyImeProtocol::Capabilities |
          (sentence == SentenceMode::EscapePinyin ? FanyImeProtocol::SentenceDraftCancelSpelling : 0u) |
          (character_set_shortcut ? FanyImeProtocol::CharacterSetShortcut
                                  : 0u));
  if (legacy) {
    hello = {};
    hello.client_id = client;
    hello.event_type = FanyImePipeEventType::ClientHello;
  }
  if (incompatible)
    ++hello.wch;
  main.Write(hello);
  if (!legacy) {
    const auto acknowledgement = replies.Read<FanyImeNamedpipeDataToTsf>();
    Require(acknowledgement.request_id == sequence,
            "Registration correlation was lost");
    if (incompatible) {
      Require(acknowledgement.msg_type == FanyImeReplyType::ProtocolMismatch,
              "Server accepted an incompatible major protocol");
      return 0;
    }
    Require(FanyImeProtocol::AcceptReply(acknowledgement, sequence),
            "Versioned registration failed");
    Require(((FanyImeProtocol::ReplyCapabilities(acknowledgement) &
              FanyImeProtocol::CharacterSetShortcut) != 0) ==
                character_set_shortcut,
            "Character-set shortcut capability was not negotiated correctly");
  }

  FanyImeNamedpipeData activation{};
  activation.event_type = FanyImePipeEventType::ClientActivated;
  activation.client_id = client;
  activation.request_id = sequence + 100;
  main.Write(activation);
  bool activated = false;
  for (int count = 0; count < 32; ++count) {
    const auto reply = workers.Read<FanyImeNamedpipeDataToTsfWorkerThread>();
    if (reply.msg_type == FanyImeWorkerReplyType::FocusSessionReady) {
      Require(std::wstring(reply.data) ==
                  std::to_wstring(activation.request_id),
              "Focus token changed");
      activated = true;
      break;
    }
  }
  Require(activated,
          "Compatible client did not reach the active session barrier");
  ULONGLONG elapsed = 0;
  if (sentence != SentenceMode::None) {
    const bool gate = sentence == SentenceMode::TeamfightGate;
    const bool roshan = sentence == SentenceMode::RoshanTrade;
    const bool revised = sentence == SentenceMode::RevisedDraft;
    const bool escape_pinyin = sentence == SentenceMode::EscapePinyin;
    const bool resume_pinyin = sentence == SentenceMode::ResumePinyin || escape_pinyin;
    const bool tactical = sentence == SentenceMode::Tactical || gate || roshan;
    const bool reuse_worker = sentence == SentenceMode::WarmModel;
    std::uint64_t next = sequence + 1000;
    auto key = [&](UINT code, wchar_t character, unsigned modifiers = 0) {
      // A real TSF client reads candidate updates on the worker pipe while typing.
      // Drain them before each key so the long spelling probe cannot fill the pipe.
      FanyImeNamedpipeDataToTsfWorkerThread update{};
      while (workers.TryRead(update)) {
        if (resume_pinyin)
          Require(update.msg_type != FanyImeWorkerReplyType::SentenceTranslationReady,
                  "An old translation reached the TSF pipe while resuming pinyin");
      }
      FanyImeNamedpipeData packet{};
      packet.event_type = FanyImePipeEventType::KeyEvent;
      packet.client_id = client;
      packet.request_id = ++next;
      packet.keycode = code;
      packet.wch = character;
      packet.modifiers_down = modifiers | FanyImePipeFlags::UiLess;
      main.Write(packet);
      const auto reply = [&] {
        try {
          return replies.Read<FanyImeNamedpipeDataToTsf>();
        } catch (const std::runtime_error &error) {
          throw std::runtime_error("Key " + std::to_string(code) + ": " + error.what());
        }
      }();
      Require(reply.request_id == next, "Sentence key correlation was lost");
      Require(reply.msg_type != FanyImeReplyType::Normal &&
                  reply.msg_type != FanyImeReplyType::CommitExactText,
              "Chinese text escaped the internal sentence draft");
      return reply;
    };
    const auto spell = [&](std::wstring_view syllables) {
      FanyImeNamedpipeDataToTsf reply{};
      for (const auto character : syllables)
        reply = key(character - L'a' + L'A', character);
      return reply;
    };
    if (sentence == SentenceMode::Candidates) {
      for (const auto &spelling_text : g_candidate_spellings) {
        const auto spelling = spell(spelling_text);
        const auto page = FanyImeUiLessPage::Parse(spelling.candidate_string);
        char utf8[4096]{};
        WideCharToMultiByte(CP_UTF8, 0, page.page.c_str(), -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
        char spell8[256]{};
        WideCharToMultiByte(CP_UTF8, 0, spelling_text.c_str(), -1, spell8, sizeof(spell8) - 1, nullptr, nullptr);
        std::cout << "CANDIDATES\t" << spell8 << "\t" << utf8 << "\n" << std::flush;
        (void)key(VK_SPACE, L' '); // keep the first candidate in the draft and move on
      }
      return 0;
    }
    const auto initial_worker = ServerTranslatorPid();
    Require((initial_worker != 0) == reuse_worker,
            "Unexpected initial state of the translator worker");
    const std::wstring expectedSource = roshan ? L"他们来抓我你们就去打盾"
        : gate ? L"等火枪露头再上" : tactical ? L"找到火枪，要不根本没法打" : resume_pinyin ? L"你好" : L"你好！";
    DWORD translator = 0;
    if (tactical) {
      std::wstring draft;
      const auto type = [&](std::wstring_view pinyin, std::wstring_view segment) {
        const auto spelling = spell(pinyin);
        const auto page = FanyImeUiLessPage::Parse(spelling.candidate_string);
        std::wistringstream candidates(page.page);
        std::wstring word;
        unsigned choice = 1;
        while (std::getline(candidates, word, L',') && word != segment)
          ++choice;
        Require(word == segment && choice <= 9,
                "Requested Chinese word was not on the first real candidate page");
        draft.append(segment);
        RequireDraft(choice == 1 ? key(VK_SPACE, L' ') :
                                  key('0' + choice, L'0' + choice), draft);
        if (sequence == 1)
          std::cout << "Tactical probe: staged " << draft.size() << " Chinese code units\n" << std::flush;
      };
      if (gate) {
        type(L"deng", L"等");
        type(L"huoqiang", L"火枪");
        type(L"loutou", L"露头");
        type(L"zai", L"再");
        type(L"shang", L"上");
      } else if (roshan) {
        type(L"tamen", L"他们");
        type(L"lai", L"来");
        type(L"zhua", L"抓");
        type(L"wo", L"我");
        type(L"nimen", L"你们");
        type(L"jiu", L"就");
        type(L"qu", L"去");
        type(L"da", L"打");
        type(L"dun", L"盾");
      } else {
        type(L"zhaodao", L"找到");
        type(L"huoqiang", L"火枪");
        draft += L"，";
        RequireDraft(key(VK_OEM_COMMA, L','), draft);
        type(L"yaobu", L"要不");
        type(L"genben", L"根本");
        type(L"mei", L"没");
        type(L"fa", L"法");
        type(L"da", L"打");
      }
    } else {
      key('N', L'n');
      const auto spawn_deadline = GetTickCount64() + 5000;
      translator = ServerTranslatorPid();
      while (!translator && GetTickCount64() < spawn_deadline) {
        Sleep(20);
        translator = ServerTranslatorPid();
      }
      Require(translator, "first spelling key did not prewarm a translator before Enter");
      spell(L"ihao");
      RequireDraft(key(VK_SPACE, L' '), L"你好");
      if (escape_pinyin) {
        spell(L"hao");
        RequireDraft(key(VK_ESCAPE, 0x1b, FanyImePipeFlags::SentenceDraftCancelSpelling), L"你好");
        RequireDraft(key(VK_ESCAPE, 0x1b), L"");
        const auto spelling = spell(L"nihao");
        const auto page = FanyImeUiLessPage::Parse(spelling.candidate_string);
        std::wistringstream candidates(page.page);
        std::wstring word;
        unsigned choice = 1;
        while (std::getline(candidates, word, L',') && word != L"你")
          ++choice;
        Require(word == L"你" && choice <= 9, "Expected a partial pick on the first real candidate page");
        const auto selected = key('0' + choice, L'0' + choice);
        Require(selected.msg_type == FanyImeReplyType::NeedToCreateWord,
                "Picking only one syllable did not leave remaining spelling");
        RequireDraft(key(VK_ESCAPE, 0x1b, FanyImePipeFlags::SentenceDraftCancelSpelling), L"你");
        RequireDraft(key(VK_ESCAPE, 0x1b), L"");
        spell(L"nihao");
        RequireDraft(key(VK_SPACE, L' '), L"你好");
      }
      if (!revised && !resume_pinyin)
        RequireDraft(key('1', L'!', 1), expectedSource);
      if (!reuse_worker && !revised && !resume_pinyin)
        Sleep(3000); // Allow prewarm to overlap simulated typing.
    }
    if (revised || resume_pinyin) {
      RequireDraft(key(VK_RETURN, L'\r'), L"你好");
      const auto marker_deadline = GetTickCount64() + 8000;
      while (GetFileAttributesW(L"translator/slow-request-started") == INVALID_FILE_ATTRIBUTES &&
             GetTickCount64() < marker_deadline)
        Sleep(10);
      Require(GetFileAttributesW(L"translator/slow-request-started") != INVALID_FILE_ATTRIBUTES,
              "First model request did not reach the slow worker");
      if (resume_pinyin) {
        key('N', L'n');
        HANDLE release = CreateFileW(L"translator/old-request-can-finish", GENERIC_WRITE, 0, nullptr,
                                     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(release != INVALID_HANDLE_VALUE, "Could not release the controlled first reply");
        CloseHandle(release);
        const auto release_deadline = GetTickCount64() + 8000;
        while (GetFileAttributesW(L"translator/old-response-written") == INVALID_FILE_ATTRIBUTES &&
               GetTickCount64() < release_deadline)
          Sleep(10);
        Require(GetFileAttributesW(L"translator/old-response-written") != INVALID_FILE_ATTRIBUTES,
                "The controlled first reply was not produced");
        const auto observe_until = GetTickCount64() + 500;
        do {
          FanyImeNamedpipeDataToTsfWorkerThread update{};
          while (workers.TryRead(update))
            Require(update.msg_type != FanyImeWorkerReplyType::SentenceTranslationReady,
                    "An old translation reached the TSF pipe while resuming pinyin");
          Sleep(10);
        } while (GetTickCount64() < observe_until);
        RequireDraft(escape_pinyin ? key(VK_ESCAPE, 0x1b, FanyImePipeFlags::SentenceDraftCancelSpelling)
                                  : key(VK_BACK, L'\b'), expectedSource);
      } else {
        RequireDraft(key('1', L'!', 1), expectedSource);
      }
    }
    const auto enter_tick = GetTickCount64();
    const auto waiting = key(VK_RETURN, L'\r');
    Require(waiting.msg_type == FanyImeReplyType::SentenceDraft,
            "Enter did not preserve the translating sentence");
    if (tactical && sequence == 1)
      std::cout << "Tactical probe: found every Chinese candidate and received Enter acknowledgement\n" << std::flush;
    std::wstring payload;
    bool finished = false;
    const auto deadline = GetTickCount64() + 20000;
    while (GetTickCount64() < deadline) {
      const auto message =
          workers.Read<FanyImeNamedpipeDataToTsfWorkerThread>(20000);
      if (message.msg_type != FanyImeWorkerReplyType::SentenceTranslationReady)
        continue;
      const auto frame = FanyImeVoiceCompositionPipe::ParseFrame(message.data);
      Require(frame.valid, "Invalid translated sentence frame");
      if (frame.first)
        payload.clear();
      payload += frame.chunk;
      if (frame.last) {
        const auto delivery = PlayChat::ParseSentenceDelivery(payload, expectedSource);
        Require(delivery.has_value(), "Translation returned an invalid or mismatched English result");
        if (tactical)
          Require(delivery->english == (roshan ? L"If they come for me, take Roshan."
                  : gate ? L"Wait until Sniper shows, then go in." : L"Find Sniper. We can't fight otherwise."),
                  "Tactical result lost its original target or condition");
        if (revised || resume_pinyin)
          Require(delivery->english == L"Wait for me. Don't engage yet.", "Unexpected replacement result");
        finished = true;
        break;
      }
    }
    Require(finished, "Offline sentence translation did not finish");
    elapsed = GetTickCount64() - enter_tick;
    if (revised) {
      Require(elapsed < 5000 && ServerTranslatorPid() && ServerTranslatorPid() != translator,
              "The new draft waited for or reused the blocked decoder");
    } else {
      Require(ServerTranslatorPid() == translator && (!reuse_worker || translator == initial_worker),
              "Translation unexpectedly replaced the worker");
    }
    if (!tactical && !revised && !resume_pinyin) {
      std::cout << (reuse_worker ? "Warm second sentence" : "First sentence (3 s simulated typing)")
                << ": Enter -> English reply " << elapsed << " ms\n";
      std::cout
          << "Real pinyin dictionary -> Chinese draft -> punctuation -> Enter -> "
             "bundled offline model -> matched English delivery passed\n";
    }
  }
  activation.event_type = FanyImePipeEventType::ClientDeactivated;
  main.Write(activation);
  return elapsed;
}

int main(int argc, char **argv) {
  try {
    if (argc == 2 && std::string_view(argv[1]) == "--escape-pinyin") {
      Probe(1, false, false, false, SentenceMode::EscapePinyin);
      std::cout << "PASS: Escape cancels spelling first, clears a bare draft, and permits a fresh translation\n";
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--resume-pinyin") {
      Probe(1, false, false, false, SentenceMode::ResumePinyin);
      std::cout << "PASS: resuming pinyin dropped the old reply and a fresh Enter translated the original draft\n";
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--revised-draft") {
      const auto elapsed = Probe(1, false, false, false, SentenceMode::RevisedDraft);
      std::cout << "PASS: real pinyin and IPC returned the edited draft in " << elapsed << " ms\n";
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--teamfight-gate") {
      std::vector<ULONGLONG> samples;
      for (unsigned sequence = 1; sequence <= 12; ++sequence)
        samples.push_back(Probe(sequence, false, false, false, SentenceMode::TeamfightGate));
      std::sort(samples.begin(), samples.end());
      std::cout << "PASS: real pinyin and IPC preserved Sniper and the engage condition"
                << " (" << samples.size() << " samples), Enter to reply median "
                << samples[samples.size() / 2] << " ms, max " << samples.back() << " ms\n";
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--roshan-trade") {
      std::vector<ULONGLONG> samples;
      for (unsigned sequence = 1; sequence <= 12; ++sequence)
        samples.push_back(Probe(sequence, false, false, false, SentenceMode::RoshanTrade));
      std::sort(samples.begin(), samples.end());
      std::cout << "PASS: real pinyin and IPC preserved the Roshan trade condition"
                << " (" << samples.size() << " samples), Enter to reply median "
                << samples[samples.size() / 2] << " ms, max " << samples.back() << " ms\n";
      return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "--candidates") {
      for (int i = 2; i < argc; ++i) {
        std::string arg(argv[i]);
        g_candidate_spellings.emplace_back(arg.begin(), arg.end());
      }
      Probe(1, false, false, false, SentenceMode::Candidates);
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--tactical-only") {
      std::vector<ULONGLONG> samples;
      for (unsigned sequence = 1; sequence <= 12; ++sequence)
        samples.push_back(Probe(sequence, false, false, false, SentenceMode::Tactical));
      std::sort(samples.begin(), samples.end());
      std::cout << "PASS: real pinyin to Sniper + otherwise sentence with no model process"
                << " (" << samples.size() << " samples), Enter -> English reply"
                << " median " << samples[samples.size() / 2] << " ms, max " << samples.back() << " ms\n";
      return 0;
    }
    Probe(1, false, false);
    Probe(2, true, false);
    Probe(3, false, true);
    Probe(4, false, false); // reconnect after the rejected client
    Probe(5, false, false, true);
    Probe(6, false, false, false, SentenceMode::ColdModel);
    Probe(7, false, false, false, SentenceMode::WarmModel);
    std::cout << "Real Server: new client, legacy client, version rejection, "
                 "reconnect and optional shortcut capability passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
