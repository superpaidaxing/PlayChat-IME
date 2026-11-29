#pragma once

#include <cstdint>
#include <optional>
#include <limits>
#include <string>
#include <string_view>

// Process-local policy, not a wire structure. All mutation belongs to the Server input worker.
namespace PlayChat
{
struct Origin
{
    std::uint64_t client = 0;
    std::uint64_t activation = 0;
    bool operator==(const Origin &other) const
    {
        return client == other.client && activation == other.activation;
    }
};

enum class EnterAction
{
    Pass,
    SelectCandidate,
    Translate,
    Consume
};
inline EnterAction EnterActionFor(bool has_pinyin, bool has_draft, bool pending, bool repeated)
{
    if (repeated || pending)
        return EnterAction::Consume;
    if (has_pinyin)
        return EnterAction::SelectCandidate;
    return has_draft ? EnterAction::Translate : EnterAction::Pass;
}

struct SentenceRequest
{
    std::uint64_t id = 0;
    Origin origin;
    std::uint64_t revision = 0;
    std::uint64_t started = 0;
    std::wstring source;
};

inline constexpr std::size_t kGameDraftLimit = 120;
inline bool CanStageGameSegment(std::size_t draft, std::size_t segment, bool punctuation)
{
    if (draft > kGameDraftLimit || segment > kGameDraftLimit - draft)
        return false;
    return !punctuation || segment < kGameDraftLimit - draft;
}

inline std::wstring CompactSentencePayload(const std::wstring &raw, const std::wstring &word,
                                           const std::wstring &caret = {})
{
    return raw + L"\t" + word + L"\t" + (caret.empty() ? L"" : L"\t" + caret);
}

inline bool IsSentencePunctuation(wchar_t ch)
{
    return (ch >= L'!' && ch <= L'/') || (ch >= L':' && ch <= L'@') || (ch >= L'[' && ch <= L'`') ||
           (ch >= L'{' && ch <= L'~');
}

inline wchar_t SentencePunctuation(wchar_t ch)
{
    switch (ch)
    {
    case L',':
        return L'，';
    case L'.':
        return L'。';
    case L'!':
        return L'！';
    case L'?':
        return L'？';
    case L':':
        return L'：';
    case L';':
        return L'；';
    default:
        return ch;
    }
}

inline bool IsSingleLine(const std::wstring &text)
{
    if (text.empty() || text.size() > 4096)
        return false;
    for (const auto ch : text)
        if (ch < 0x20 || ch == 0x7F || ch == 0x2028 || ch == 0x2029)
            return false;
    return true;
}

inline bool IsEnglishResult(const std::wstring &text)
{
    if (!IsSingleLine(text))
        return false;
    bool visible = false;
    for (const auto ch : text)
    {
        const auto cp = static_cast<std::uint32_t>(ch);
        if ((cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xD800 && cp <= 0xDFFF) ||
            cp >= 0x20000)
            return false;
        visible = visible || ch > L' ';
    }
    return visible;
}

struct SentenceDelivery
{
    std::uint64_t id;
    std::wstring english;
};

inline std::uint64_t ParseSentenceDeliveryId(std::wstring_view field)
{
    if (field.empty() || field.size() > 20)
        return 0;
    std::uint64_t id = 0;
    for (const auto ch : field)
    {
        if (ch < L'0' || ch > L'9' || id > ((std::numeric_limits<std::uint64_t>::max)() - (ch - L'0')) / 10)
            return 0;
        id = id * 10 + (ch - L'0');
    }
    return id;
}

inline std::optional<SentenceDelivery> ParseSentenceDelivery(const std::wstring &payload,
                                                             const std::wstring &current_draft)
{
    const std::wstring_view view{payload};
    const auto first = view.find(L'\t');
    if (first == std::wstring_view::npos)
        return std::nullopt;
    const auto id = ParseSentenceDeliveryId(view.substr(0, first));
    const auto second = view.find(L'\t', first + 1);
    if (!id || second == std::wstring_view::npos || view.substr(first + 1, second - first - 1) != current_draft ||
        current_draft.empty())
        return std::nullopt;
    auto english = payload.substr(second + 1);
    if (!IsEnglishResult(english))
        return std::nullopt;
    return SentenceDelivery{id, std::move(english)};
}

class SentenceDraft
{
  public:
    void activate(Origin origin)
    {
        if (!(origin == origin_))
        {
            clear();
            origin_ = origin;
        }
    }
    const std::wstring &text() const
    {
        return text_;
    }
    bool pending() const
    {
        return pending_.has_value();
    }
    void resume_editing()
    {
        if (pending_ || ready_)
            invalidate();
    }
    bool append(const std::wstring &part)
    {
        if (!IsSingleLine(part) || text_.size() + part.size() > 512)
            return false;
        invalidate();
        text_ += part;
        return true;
    }
    bool backspace()
    {
        if (text_.empty())
            return false;
        invalidate();
        const auto last = static_cast<std::uint32_t>(text_.back());
        text_.pop_back();
        if (last >= 0xDC00 && last <= 0xDFFF && !text_.empty() && static_cast<std::uint32_t>(text_.back()) >= 0xD800 &&
            static_cast<std::uint32_t>(text_.back()) <= 0xDBFF)
            text_.pop_back();
        return true;
    }
    void clear()
    {
        invalidate();
        text_.clear();
    }
    std::optional<SentenceRequest> begin(std::uint64_t now)
    {
        if (text_.empty() || pending_)
            return std::nullopt;
        if (ready_)
        {
            ++revision_;
            ready_.reset();
        }
        pending_ = SentenceRequest{++serial_, origin_, revision_, now, text_};
        return pending_;
    }
    bool complete(const SentenceRequest &request, const std::wstring &english, std::uint64_t now)
    {
        if (!matches(request, pending_))
            return false;
        pending_.reset();
        if (now < request.started || now - request.started > 15000 || !IsEnglishResult(english))
            return false;
        ready_ = request;
        return true;
    }
    bool failed(const SentenceRequest &request)
    {
        if (!matches(request, pending_))
            return false;
        pending_.reset();
        return true;
    }
    bool committed(const SentenceRequest &request)
    {
        if (!matches(request, ready_))
            return false;
        clear();
        return true;
    }

  private:
    bool matches(const SentenceRequest &request, const std::optional<SentenceRequest> &expected) const
    {
        return expected && expected->id == request.id && request.origin == origin_ && request.revision == revision_ &&
               request.source == text_;
    }
    void invalidate()
    {
        ++revision_;
        pending_.reset();
        ready_.reset();
    }
    Origin origin_;
    std::uint64_t revision_ = 0;
    std::uint64_t serial_ = 0;
    std::wstring text_;
    std::optional<SentenceRequest> pending_;
    std::optional<SentenceRequest> ready_;
};
} // namespace PlayChat
