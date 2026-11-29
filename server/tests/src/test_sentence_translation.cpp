#include "engine/contracts/sentence_translation.h"
#include "ipc/tactical_translation.h"
#include "tests/includes/test_framework.h"

using namespace PlayChat;

TEST_CASE(sentence_candidates_remain_a_draft_until_translation_commit)
{
    SentenceDraft draft;
    draft.activate({1, 10});
    REQUIRE(draft.append(L"我们"));
    REQUIRE(draft.append(L"撤退。"));
    REQUIRE_EQ(draft.text(), std::wstring(L"我们撤退。"));
    REQUIRE(EnterActionFor(true, true, false, false) == EnterAction::SelectCandidate);
    REQUIRE(EnterActionFor(false, true, false, false) == EnterAction::Translate);
    auto request = draft.begin(100);
    REQUIRE(request.has_value());
    REQUIRE(!draft.begin(101).has_value());
    REQUIRE(EnterActionFor(false, true, true, false) == EnterAction::Consume);
    REQUIRE(draft.complete(*request, L"Let's retreat.", 120));
    REQUIRE_EQ(draft.text(), std::wstring(L"我们撤退。"));
    REQUIRE(draft.committed(*request));
    REQUIRE(draft.text().empty());
}

TEST_CASE(sentence_late_translation_cannot_follow_focus_or_source_changes)
{
    SentenceDraft draft;
    draft.activate({1, 10});
    REQUIRE(draft.append(L"撤退"));
    auto old = *draft.begin(0);
    REQUIRE(draft.append(L"！"));
    REQUIRE(!draft.complete(old, L"Retreat", 10));
    auto newer = *draft.begin(11);
    draft.activate({2, 20});
    REQUIRE(!draft.complete(newer, L"Retreat!", 12));
    REQUIRE(draft.text().empty());
    REQUIRE(draft.append(L"集合"));
    auto focused = *draft.begin(13);
    draft.activate({2, 21});
    REQUIRE(!draft.complete(focused, L"Group up", 14));
}

TEST_CASE(resuming_pinyin_retires_the_old_translation_even_if_the_draft_is_unchanged)
{
    SentenceDraft draft;
    draft.activate({1, 10});
    REQUIRE(draft.append(L"先别打"));
    const auto first = *draft.begin(100);
    draft.resume_editing();
    REQUIRE_EQ(draft.text(), first.source);
    REQUIRE(!draft.pending());
    REQUIRE(!draft.complete(first, L"Don't fight yet.", 110));

    const auto retry = draft.begin(120);
    REQUIRE(retry.has_value());
    REQUIRE(retry->id != first.id);
    REQUIRE(draft.complete(*retry, L"Don't fight yet.", 130));
    draft.resume_editing();
    REQUIRE(!draft.committed(*retry));
    REQUIRE_EQ(draft.text(), first.source);
}

TEST_CASE(sentence_timeout_and_invalid_output_preserve_chinese)
{
    SentenceDraft draft;
    draft.activate({1, 1});
    REQUIRE(draft.append(L"集合"));
    auto timed = *draft.begin(0);
    REQUIRE(!draft.complete(timed, L"Group up", 15001));
    REQUIRE_EQ(draft.text(), std::wstring(L"集合"));
    auto bad = *draft.begin(16000);
    REQUIRE(!draft.complete(bad, L"集合", 16001));
    REQUIRE_EQ(draft.text(), std::wstring(L"集合"));
    auto multiline = *draft.begin(17000);
    REQUIRE(!draft.complete(multiline, L"a\nb", 17001));
    auto retry = *draft.begin(18000);
    REQUIRE(draft.complete(retry, L"Group up", 18001));
    REQUIRE(!draft.committed(timed));
    REQUIRE(draft.committed(retry));
}

TEST_CASE(sentence_backspace_erases_a_unicode_character_and_invalidates_pending)
{
    SentenceDraft draft;
    draft.activate({4, 4});
    REQUIRE(draft.append(std::wstring({L'好', wchar_t(0xD83D), wchar_t(0xDE00)})));
    auto old = *draft.begin(0);
    REQUIRE(draft.backspace());
    REQUIRE_EQ(draft.text(), std::wstring(L"好"));
    REQUIRE(!draft.complete(old, L"Good", 1));
    draft.clear();
    REQUIRE(draft.text().empty());
    REQUIRE(!draft.begin(2));
    REQUIRE(!draft.append(std::wstring(513, L'好')));
    REQUIRE(!draft.append(L"a\nb"));
    REQUIRE(EnterActionFor(false, false, false, false) == EnterAction::Pass);
    REQUIRE(EnterActionFor(false, false, false, true) == EnterAction::Consume);
}

TEST_CASE(sentence_delivery_rejects_wrong_draft_and_invalid_model_text)
{
    REQUIRE(!ParseSentenceDelivery(L"7\t集合\tGroup up", L"撤退"));
    REQUIRE(!ParseSentenceDelivery(L"0\t集合\tGroup up", L"集合"));
    REQUIRE(!ParseSentenceDelivery(L"7x\t集合\tGroup up", L"集合"));
    REQUIRE(!ParseSentenceDelivery(L"7\t集合\t集合", L"集合"));
    REQUIRE(!ParseSentenceDelivery(L"7\t集合\tGroup\nup", L"集合"));
    auto delivery = ParseSentenceDelivery(L"7\t集合\tGroup up", L"集合");
    REQUIRE(delivery.has_value());
    REQUIRE_EQ(delivery->id, std::uint64_t(7));
    REQUIRE_EQ(delivery->english, std::wstring(L"Group up"));
}

TEST_CASE(sentence_can_retry_after_a_host_rejects_english_delivery)
{
    SentenceDraft draft;
    draft.activate({1, 1});
    REQUIRE(draft.append(L"集合"));
    auto first = *draft.begin(0);
    REQUIRE(draft.complete(first, L"Group up", 1));
    auto retry = draft.begin(2);
    REQUIRE(retry.has_value());
    REQUIRE(!draft.committed(first));
    REQUIRE_EQ(draft.text(), std::wstring(L"集合"));
    REQUIRE(draft.complete(*retry, L"Group up", 3));
    REQUIRE(draft.committed(*retry));
}

TEST_CASE(sentence_punctuation_is_staged_without_turning_candidate_digits_into_text)
{
    REQUIRE(IsSentencePunctuation(L'!'));
    REQUIRE(IsSentencePunctuation(L','));
    REQUIRE(!IsSentencePunctuation(L'1'));
    REQUIRE(!IsSentencePunctuation(L'a'));
    REQUIRE(!IsSentencePunctuation(L'\r'));
    REQUIRE_EQ(SentencePunctuation(L','), L'，');
    REQUIRE_EQ(SentencePunctuation(L'.'), L'。');
    REQUIRE_EQ(SentencePunctuation(L'!'), L'！');
    REQUIRE_EQ(SentencePunctuation(L'?'), L'？');
    REQUIRE_EQ(SentencePunctuation(L'-'), L'-');
}

TEST_CASE(sentence_capacity_rejects_selection_before_consuming_pinyin)
{
    REQUIRE(CanStageGameSegment(118, 1, false));
    REQUIRE(CanStageGameSegment(118, 1, true));
    REQUIRE(!CanStageGameSegment(119, 1, true));
    REQUIRE(!CanStageGameSegment(120, 1, false));
    REQUIRE(!CanStageGameSegment(121, 0, false));
    REQUIRE_EQ(CompactSentencePayload(L"hao", L"你好", L"2"), std::wstring(L"hao\t你好\t\t2"));
    REQUIRE(CompactSentencePayload(std::wstring(64, L'a'), std::wstring(120, L'好'), L"64").size() < 200);
}

TEST_CASE(tactical_target_actions_retain_the_hero_and_condition)
{
    const std::pair<std::wstring_view, std::wstring_view> cases[]{
        {L"找到火枪，要不根本没法打", L"Find Sniper. We can't fight otherwise."},
        {L"先找狙击手不然打不了", L"Find Sniper first. We can't fight otherwise."},
        {L"必须找到 SNIPER, 否则这波没法打！", L"We have to find Sniper. We can't take this fight otherwise."},
        {L"先切火枪，别打前排", L"Jump Sniper first. Don't hit the frontline."},
        {L"先集火小鱼", L"Focus Slark first."},
        {L"先杀火女，不然根本打不了", L"Kill Lina first. We can't fight otherwise."},
        {L"火枪没露头，先别开", L"Sniper hasn't shown yet. Don't engage yet."},
        {L"没找到火枪先别打", L"Don't fight until we find Sniper."},
        {L"等找到火枪，再打", L"Wait until we find Sniper, then fight."},
        {L"先切白牛，不然这波没法打", L"Jump Spirit Breaker first. We can't take this fight otherwise."},
        {L"先把火枪找出来，要不然没法打", L"Find Sniper first. We can't fight otherwise."},
        {L"我去找 Ｓｎｉｐｅｒ", L"I'll go find Sniper."},
    };
    for (const auto &[source, expected] : cases)
    {
        const auto result = TranslateTacticalSentence(source);
        REQUIRE(IsEnglishResult(result));
        REQUIRE_EQ(result, std::wstring(expected));
    }
}

TEST_CASE(tactical_team_chat_preserves_subject_lane_and_action)
{
    const std::pair<std::wstring_view, std::wstring_view> cases[]{
        {L"你们推中，我去带下", L"Push mid. I'll push bot."},
        {L"你们先守家我去带上线", L"Defend base first. I'll push top."},
        {L"先别打，等我T过来。", L"Don't fight yet. Wait for my TP."},
        {L"先别开等我到位", L"Don't engage yet. Wait for me to get in position."},
        {L"先别上，等我们到", L"Don't go in yet. Wait for us to get there."},
        {L"我先控火女，你留晕给后排", L"I'll disable Lina first. Save your stun for the backline."},
        {L"我先控火女，你留晕给火枪", L"I'll disable Lina first. Save your stun for Sniper."},
        {L"这波别追，先把线处理了", L"Don't chase. Clear the wave first."},
        {L"别救我，你们直接走", L"Leave me. Just get out."},
        {L"先别取消暂停，他马上重连", L"Don't unpause yet. He's reconnecting soon."},
        {L"别救我", L"Don't save me."},
    };
    for (const auto &[source, expected] : cases)
        REQUIRE_EQ(TranslateTacticalSentence(source), std::wstring(expected));
}

TEST_CASE(tactical_translation_rejects_unsupported_or_ambiguous_whole_sentences)
{
    const std::wstring_view cases[]{
        L"我已经找到火枪了，这波可以打",
        L"找到火枪了，要不根本没法打",
        L"找到火枪",
        L"要不找火枪？",
        L"找到火枪，不然根本没法打？",
        L"他说先找火枪，不然没法打",
        L"别找火枪，先保我们大哥",
        L"找到火枪，不然没法打肉山",
        L"找到火枪，不然没法打，我先拉野",
        L"找到狙击手雕像，不然没法打",
        L"找到飞机，不然没法打",
        L"你们推中，等我到了我去带下",
        L"我先控火女，你别把晕也交给她",
        L"我先控火女，你留晕给后排先别打",
        L"先别打，等我T过来再开雾",
        L"先别取消暂停，他可能马上重连",
        L"别救我，我在开玩笑",
        L"你拉野吧，我先把线控在塔前",
        L"冰女复活还有九秒，大招还有九十秒",
        L"今天晚上一起吃饭吧",
        L"先找火枪\n要不没法打",
        L"\u3000",
    };
    for (const auto source : cases)
        REQUIRE(TranslateTacticalSentence(source).empty());
    REQUIRE(TranslateTacticalSentence(std::wstring(121, L'找')).empty());
}

TEST_CASE(tactical_wait_gate_keeps_the_actor_trigger_and_follow_up)
{
    const std::pair<std::wstring_view, std::wstring_view> cases[]{
        {L"等潮汐T过来再开团", L"Wait until Tidehunter TPs in, then engage."},
        {L"等火枪露头，再上", L"Wait until Sniper shows, then go in."},
        {L"等火枪露头再上", L"Wait until Sniper shows, then go in."},
        {L"等冰女到了再打", L"Wait until Crystal Maiden gets here, then fight."},
        {L"等我到位再开团。", L"Wait until I'm in position, then engage."},
        {L"等我们到了，再开", L"Wait until we get there, then engage."},
        {L"等我找到火枪再开团", L"Wait until I find Sniper, then engage."},
        {L"等我们找到火枪，再打", L"Wait until we find Sniper, then fight."},
    };
    for (const auto &[source, expected] : cases)
        REQUIRE_EQ(TranslateTacticalSentence(source), std::wstring(expected));

    for (const auto source : {L"别等潮汐到了再开", L"等潮汐没到再开团", L"等火枪露头再上吗",
                              L"等我到位再开会", L"听说等潮汐到了再打", L"等潮汐到了再打或者撤",
                              L"等我先到位再开团", L"等他们到位再打", L"等火枪露头再别打"})
        REQUIRE(TranslateTacticalSentence(source).empty());
}

TEST_CASE(tactical_roshan_trade_preserves_the_condition_and_the_two_roles)
{
    const std::pair<std::wstring_view, std::wstring_view> cases[]{
        {L"他们来抓我你们就去打盾", L"If they come for me, take Roshan."},
        {L"他们来抓我，你们就打肉山。", L"If they come for me, take Roshan."},
        {L"他们没来抓我，你们先别打盾", L"They haven't come for me. Don't take Roshan yet."},
        {L"我带下把他们拉过来，你们打盾", L"I'll push bot to draw them over. You take Roshan."},
        {L"你们带下把他们拉过来我去打盾", L"Push bot to draw them over. I'll take Roshan."},
        {L"我带上线把他们拉过来你们去打盾", L"I'll push top to draw them over. You take Roshan."},
    };
    for (const auto &[source, expected] : cases)
        REQUIRE_EQ(TranslateTacticalSentence(source), std::wstring(expected));

    for (const auto source : {L"他们已经来抓我，你们就去打盾", L"他们没来抓我，你们就去打盾",
                              L"他们来抓我，你们现在别打盾", L"他们来抓我，你们就去打盾吗",
                              L"他们来抓我你们就去打盾，我不会死", L"我不带下把他们拉过来，你们打盾",
                              L"他让我带下把他们拉过来，你们打盾", L"我带下把他们拉过来，你们打盾或者推高地"})
        REQUIRE(TranslateTacticalSentence(source).empty());
}

TEST_CASE(tactical_bkb_gate_keeps_both_actions_and_the_end_condition)
{
    const std::pair<std::wstring_view, std::wstring_view> cases[]{
        {L"先逼火枪交BKB，等结束再开", L"Force Sniper's BKB, then engage when it wears off."},
        {L"先逼小鱼交bkb等BKB结束再打", L"Force Slark's BKB, then fight when it wears off."},
        {L"先逼火女开ＢＫＢ，等BKB结束再上。", L"Force Lina's BKB, then go in when it wears off."},
    };
    for (const auto &[source, expected] : cases)
        REQUIRE_EQ(TranslateTacticalSentence(source), std::wstring(expected));

    for (const auto source : {L"火枪没BKB，这波可以开", L"先逼火枪交BKB，等团战结束再开",
                              L"先别逼火枪交BKB，等结束再开", L"先逼火枪交BKB，等结束再开吗",
                              L"先逼火枪交BKB，等结束再开或者撤", L"先逼火枪交BKB，等队友到了再开",
                              L"逼火枪交BKB了，等结束再开", L"先逼火枪交BKB，没结束别开",
                              L"先逼他交BKB，等结束再开", L"先逼火枪交BKB，等结束再开会"})
        REQUIRE(TranslateTacticalSentence(source).empty());
}
