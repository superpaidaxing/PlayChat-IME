#include "tactical_translation.h"
#include "engine/contracts/sentence_translation.h"

namespace
{
using Text = std::wstring_view;
constexpr Text kSpaces = L" \u3000";
constexpr Text kClauseSeparators = L",，;；";

struct Phrase
{
    Text chinese;
    Text english;
};

Text Trim(Text text)
{
    const auto first = text.find_first_not_of(kSpaces);
    if (first == Text::npos)
        return {};
    const auto last = text.find_last_not_of(kSpaces);
    return text.substr(first, last - first + 1);
}

bool TakePrefix(Text &text, Text prefix)
{
    if (text.substr(0, prefix.size()) != prefix)
        return false;
    text = Trim(text.substr(prefix.size()));
    return true;
}

bool TakeSuffix(Text &text, Text suffix)
{
    if (text.size() < suffix.size() || text.substr(text.size() - suffix.size()) != suffix)
        return false;
    text = Trim(text.substr(0, text.size() - suffix.size()));
    return true;
}

wchar_t FoldAscii(wchar_t ch)
{
    if (ch >= L'Ａ' && ch <= L'Ｚ')
        ch = L'A' + (ch - L'Ａ');
    if (ch >= L'ａ' && ch <= L'ｚ')
        ch = L'a' + (ch - L'ａ');
    return ch >= L'A' && ch <= L'Z' ? ch + (L'a' - L'A') : ch;
}

bool Matches(Text text, Text phrase)
{
    if (text.size() != phrase.size())
        return false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (FoldAscii(text[i]) != FoldAscii(phrase[i]))
            return false;
    }
    return true;
}

template <std::size_t N> Text Lookup(Text text, const Phrase (&phrases)[N])
{
    for (const auto &[chinese, english] : phrases)
    {
        if (Matches(text, chinese))
            return english;
    }
    return {};
}

std::wstring Render(Text prefix, Text field, Text suffix)
{
    std::wstring result(prefix);
    result.append(field);
    result.append(suffix);
    return result;
}

std::wstring Join(Text first, Text second)
{
    return Render(first, L" ", second);
}

Text HeroName(Text text)
{
    // Common, unambiguous player aliases. Generic nouns such as 飞机 are left to V4.
    static constexpr Phrase names[]{
        {L"火枪", L"Sniper"},
        {L"狙击手", L"Sniper"},
        {L"矮人火枪手", L"Sniper"},
        {L"Sniper", L"Sniper"},
        {L"火女", L"Lina"},
        {L"莉娜", L"Lina"},
        {L"Lina", L"Lina"},
        {L"小鱼", L"Slark"},
        {L"斯拉克", L"Slark"},
        {L"小鱼人", L"Slark"},
        {L"Slark", L"Slark"},
        {L"白牛", L"Spirit Breaker"},
        {L"裂魂人", L"Spirit Breaker"},
        {L"敌法", L"Anti-Mage"},
        {L"敌法师", L"Anti-Mage"},
        {L"宙斯", L"Zeus"},
        {L"幽鬼", L"Spectre"},
        {L"谜团", L"Enigma"},
        {L"潮汐", L"Tidehunter"},
        {L"潮汐猎人", L"Tidehunter"},
        {L"冰女", L"Crystal Maiden"},
        {L"水晶室女", L"Crystal Maiden"},
        {L"影魔", L"Shadow Fiend"},
        {L"小小", L"Tiny"},
        {L"斧王", L"Axe"},
        {L"风行", L"Windranger"},
        {L"先知", L"Nature's Prophet"},
        {L"莱恩", L"Lion"},
        {L"虚空假面", L"Faceless Void"},
        {L"虚无之灵", L"Void Spirit"},
        {L"黑鸟", L"Outworld Destroyer"},
        {L"拍拍熊", L"Ursa"},
        {L"水人", L"Morphling"},
        {L"美杜莎", L"Medusa"},
        {L"术士", L"Warlock"},
    };
    return Lookup(text, names);
}

std::wstring TargetOrder(Text source, bool hasOtherwise = false)
{
    struct Order
    {
        Text prefix;
        Text english;
        Text ending;
    };
    static constexpr Order orders[]{
        {L"必须找到", L"We have to find ", L"."}, {L"得先找到", L"We need to find ", L" first."},
        {L"先找到", L"Find ", L" first."},        {L"先找", L"Find ", L" first."},
        {L"先集火", L"Focus ", L" first."},       {L"先切", L"Jump ", L" first."},
        {L"先杀", L"Kill ", L" first."},          {L"先秒", L"Burst down ", L" first."},
        {L"先控", L"Disable ", L" first."},       {L"我去找", L"I'll go find ", L"."},
        {L"你去找", L"Go find ", L"."},
    };
    if (hasOtherwise)
    {
        // Without the consequence clause, 找到 can also report a discovery.
        auto target = source;
        if (TakePrefix(target, L"找到"))
        {
            if (const auto name = HeroName(target); !name.empty())
                return Render(L"Find ", name, L".");
        }
    }
    for (const auto &[prefix, english, ending] : orders)
    {
        auto target = source;
        if (TakePrefix(target, prefix))
        {
            if (const auto name = HeroName(target); !name.empty())
                return Render(english, name, ending);
        }
    }
    if (TakePrefix(source, L"先把") && TakeSuffix(source, L"找出来"))
    {
        if (const auto name = HeroName(source); !name.empty())
            return Render(L"Find ", name, L" first.");
    }
    return {};
}

std::wstring Otherwise(Text source)
{
    static constexpr Text connectors[]{L"要不然", L"不然", L"否则", L"要不"};
    static constexpr Phrase outcomes[]{
        {L"没法打", L"We can't fight otherwise."},
        {L"根本没法打", L"We can't fight otherwise."},
        {L"打不了", L"We can't fight otherwise."},
        {L"根本打不了", L"We can't fight otherwise."},
        {L"这波没法打", L"We can't take this fight otherwise."},
        {L"这波根本没法打", L"We can't take this fight otherwise."},
        {L"这波打不了", L"We can't take this fight otherwise."},
    };
    for (const auto connector : connectors)
    {
        const auto offset = source.find(connector);
        if (offset == Text::npos)
            continue;
        const auto consequence = Lookup(Trim(source.substr(offset + connector.size())), outcomes);
        if (consequence.empty())
            continue;
        auto order = Trim(source.substr(0, offset));
        if (!order.empty() && kClauseSeparators.find(order.back()) != Text::npos)
            order = Trim(order.substr(0, order.size() - 1));
        if (auto english = TargetOrder(order, true); !english.empty())
            return Join(english, consequence);
    }
    return {};
}

Text HoldAction(Text source)
{
    static constexpr Phrase holds[]{
        {L"先别打", L"Don't fight yet."},    {L"这波先别打", L"Don't fight yet."}, {L"先别开", L"Don't engage yet."},
        {L"先别开团", L"Don't engage yet."}, {L"先别上", L"Don't go in yet."},
    };
    return Lookup(source, holds);
}

Text LaneAction(Text action)
{
    static constexpr Phrase actions[]{
        {L"推中", L"push mid"},      {L"推中路", L"push mid"},
        {L"推上", L"push top"},      {L"推上路", L"push top"},
        {L"推下", L"push bot"},      {L"推下路", L"push bot"},
        {L"带中", L"push mid"},      {L"带中线", L"push mid"},
        {L"带上", L"push top"},      {L"带上路", L"push top"},
        {L"带上线", L"push top"},    {L"带下", L"push bot"},
        {L"带下路", L"push bot"},    {L"带下线", L"push bot"},
        {L"守家", L"defend base"},   {L"守高地", L"defend high ground"},
        {L"守中", L"defend mid"},    {L"守上", L"defend top"},
        {L"守下", L"defend bot"},    {L"打肉山", L"take Roshan"},
        {L"拉野", L"pull the camp"},
    };
    return Lookup(action, actions);
}

std::wstring LaneAssignment(Text first, Text second)
{
    if (!TakePrefix(first, L"你们") || !(TakePrefix(second, L"我去") || TakePrefix(second, L"我")))
        return {};
    const bool teamFirst = TakePrefix(first, L"先");
    const auto teamAction = LaneAction(first);
    const auto ownAction = LaneAction(second);
    if (teamAction.empty() || ownAction.empty())
        return {};
    std::wstring english(teamAction);
    english.front() -= L'a' - L'A';
    english += teamFirst ? L" first. I'll " : L". I'll ";
    english.append(ownAction);
    english += L".";
    return english;
}

bool IsRoshanOrder(Text action)
{
    TakePrefix(action, L"去");
    return action == L"打盾" || action == L"打肉山";
}

std::wstring RoshanTrade(Text first, Text second)
{
    auto order = second;
    if (first == L"他们来抓我" && TakePrefix(order, L"你们就") && IsRoshanOrder(order))
        return L"If they come for me, take Roshan.";
    order = second;
    if (first == L"他们没来抓我" && TakePrefix(order, L"你们先别") && IsRoshanOrder(order))
        return L"They haven't come for me. Don't take Roshan yet.";

    const bool ownLane = TakePrefix(first, L"我");
    if (!ownLane && !TakePrefix(first, L"你们"))
        return {};
    if (!TakeSuffix(first, L"把他们拉过来") ||
        !TakePrefix(second, ownLane ? L"你们" : L"我") || !IsRoshanOrder(second))
        return {};

    const auto lane = LaneAction(first);
    if (lane.substr(0, 5) != L"push ")
        return {};
    if (ownLane)
        return Render(L"I'll ", lane, L" to draw them over. You take Roshan.");
    return Render(L"Push ", lane.substr(5), L" to draw them over. I'll take Roshan.");
}

std::wstring WaitCondition(Text source)
{
    static constexpr Phrase positions[]{
        {L"我到位", L"I'm in position"}, {L"我到了", L"I get there"}, {L"我们到位", L"we're in position"},
        {L"我们到了", L"we get there"},
    };
    if (const auto position = Lookup(source, positions); !position.empty())
        return std::wstring(position);

    static constexpr Phrase findings[]{
        {L"我们找到", L"we find "}, {L"找到", L"we find "}, {L"我找到", L"I find "},
    };
    for (const auto &[phrase, english] : findings)
    {
        auto hero = source;
        if (TakePrefix(hero, phrase))
        {
            if (const auto name = HeroName(hero); !name.empty())
                return Render(english, name, {});
        }
    }

    static constexpr Phrase triggers[]{
        {L"TP过来", L" TPs in"}, {L"T过来", L" TPs in"}, {L"到了", L" gets here"}, {L"到位", L" is in position"},
        {L"露头", L" shows"},
    };
    for (const auto &[phrase, english] : triggers)
    {
        auto hero = source;
        // TP is also written as tp or ＴＰ, like hero names in chat.
        if (hero.size() >= phrase.size() && Matches(hero.substr(hero.size() - phrase.size()), phrase))
        {
            if (const auto name = HeroName(Trim(hero.substr(0, hero.size() - phrase.size()))); !name.empty())
                return Render(name, english, {});
        }
    }
    return {};
}

Text FightAction(Text followUp)
{
    static constexpr Phrase next[]{
        {L"再打", L"fight"}, {L"再开", L"engage"}, {L"再开团", L"engage"}, {L"再上", L"go in"},
    };
    return Lookup(followUp, next);
}

std::wstring WaitThenAct(Text prerequisite, Text followUp)
{
    const auto action = FightAction(followUp);
    if (action.empty() || !TakePrefix(prerequisite, L"等"))
        return {};
    const auto condition = WaitCondition(prerequisite);
    if (condition.empty())
        return {};
    auto result = Render(L"Wait until ", condition, L", then ");
    result.append(action).append(L".");
    return result;
}

std::wstring ForceBkbThenFight(Text first, Text second)
{
    constexpr Text bkb = L"BKB";
    if (!TakePrefix(first, L"先逼") || first.size() <= bkb.size() ||
        !Matches(first.substr(first.size() - bkb.size()), bkb) || !TakePrefix(second, L"等"))
        return {};
    first = Trim(first.substr(0, first.size() - bkb.size()));
    if (!TakeSuffix(first, L"交") && !TakeSuffix(first, L"开"))
        return {};
    const auto hero = HeroName(first);
    if (hero.empty())
        return {};

    if (Matches(second.substr(0, bkb.size()), bkb))
        second = Trim(second.substr(bkb.size()));
    if (!TakePrefix(second, L"结束"))
        return {};
    const auto action = FightAction(second);
    if (action.empty())
        return {};

    auto result = Render(L"Force ", hero, L"'s BKB, then ");
    result.append(action).append(L" when it wears off.");
    return result;
}

std::wstring TranslatePair(Text first, Text second)
{
    if (auto assignment = LaneAssignment(first, second); !assignment.empty())
        return assignment;
    if (auto trade = RoshanTrade(first, second); !trade.empty())
        return trade;
    if (auto engagement = ForceBkbThenFight(first, second); !engagement.empty())
        return engagement;

    if (const auto hold = HoldAction(first); !hold.empty())
    {
        static constexpr Phrase waits[]{
            {L"等我T过来", L"Wait for my TP."},
            {L"等我TP过来", L"Wait for my TP."},
            {L"等我TP", L"Wait for my TP."},
            {L"等我到", L"Wait for me to get there."},
            {L"等我到位", L"Wait for me to get in position."},
            {L"等我过来", L"Wait for me to get there."},
            {L"等我们到", L"Wait for us to get there."},
        };
        if (const auto wait = Lookup(second, waits); !wait.empty())
            return Join(hold, wait);
    }

    auto target = first;
    if (second == L"先别打" && TakePrefix(target, L"没找到"))
    {
        if (const auto name = HeroName(target); !name.empty())
            return Render(L"Don't fight until we find ", name, L".");
    }
    if (auto ordered = WaitThenAct(first, second); !ordered.empty())
        return ordered;
    target = first;
    if (const auto hold = HoldAction(second); !hold.empty() && TakeSuffix(target, L"没露头"))
    {
        if (const auto name = HeroName(target); !name.empty())
            return Join(Render(name, L" hasn't shown yet.", {}), hold);
    }

    target = first;
    auto nextTarget = second;
    if (TakePrefix(target, L"我先控") && TakePrefix(nextTarget, L"你留晕给"))
    {
        const auto firstHero = HeroName(target);
        const auto nextHero = nextTarget == L"后排" ? Text(L"the backline") : HeroName(nextTarget);
        if (!firstHero.empty() && !nextHero.empty())
            return Join(Render(L"I'll disable ", firstHero, L" first."),
                        Render(L"Save your stun for ", nextHero, L"."));
    }

    if (second == L"别打前排")
    {
        if (const auto order = TargetOrder(first); !order.empty())
            return Join(order, L"Don't hit the frontline.");
    }
    if ((first == L"这波别追" || first == L"别追") && second == L"先把线处理了")
        return L"Don't chase. Clear the wave first.";
    if (first == L"别救我" && (second == L"你们直接走" || second == L"直接走"))
        return L"Leave me. Just get out.";
    if ((first == L"先别取消暂停" || first == L"别取消暂停" || first == L"先别解暂停") && second == L"他马上重连")
        return L"Don't unpause yet. He's reconnecting soon.";
    return {};
}
} // namespace

std::wstring PlayChat::TranslateTacticalSentence(std::wstring_view source)
{
    if (source.size() > kGameDraftLimit)
        return {};
    source = Trim(source);
    if (!source.empty() && Text(L"。.!！").find(source.back()) != Text::npos)
        source = Trim(source.substr(0, source.size() - 1));

    if (auto result = Otherwise(source); !result.empty())
        return result;
    if (const auto comma = source.find_first_of(kClauseSeparators); comma != Text::npos)
        return TranslatePair(Trim(source.substr(0, comma)), Trim(source.substr(comma + 1)));

    // A small set of explicit clause markers also covers hurried chat without punctuation.
    static constexpr Text boundaries[]{L"等", L"我", L"你们", L"你留晕给", L"先别打", L"再打", L"再开", L"再上"};
    for (const auto boundary : boundaries)
    {
        if (const auto offset = source.find(boundary, 1); offset != Text::npos)
        {
            if (auto result = TranslatePair(Trim(source.substr(0, offset)), Trim(source.substr(offset)));
                !result.empty())
                return result;
        }
    }
    if (source == L"别救我")
        return L"Don't save me.";
    return TargetOrder(source);
}
