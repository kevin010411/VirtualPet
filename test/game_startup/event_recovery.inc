// Small v47 event tables mounted on the host SD stub. The normal session,
// controller, event interpreter and clock run unchanged.
struct EventFixture
{
    Scenario data;
    uint8_t bytes[256] = {};
    SdFat sd{bytes, sizeof(bytes)};
    PetStorage storage{&sd};
    AssetResources resources{&sd};
    Renderer renderer{nullptr, resources};
    FakeAppearanceLoader appearance;
    Pet pet;
    Game game{pet, storage, renderer, resources, appearance};

    EventFixture()
    {
        hostMillis = 0;
        scenario = &data;
        auto &e = data.events;
        e.linkCount = 1;
        e.statEventNodesOffset = 60;
        e.statEventNodeCount = 5;
        e.statEventEdgesOffset = 160;
        e.statEventConditionsOffset = 180;
        e.statEventPagesOffset = 200;
        e.statEventPageCount = 3;
        e.statEventEffectsOffset = 220;
    }

    void step()
    {
        hostMillis += 500;
        game.loop_game();
    }
};

void testOnlyFinalEventSelectsEvolution()
{
    EventFixture f;
    f.data.events.linkCount = 2;
    auto &b = f.bytes;
    b[12] = 3;   // Action 0 enters node 0.
    b[66] = 5;   // Intermediate node would select route 4.
    b[68] = 1;
    b[160] = 1;  // Unconditional edge to node 1.
    PetBehaviorConfig config = {};
    for (uint8_t encoded : {0, 1, 255})
    {
        b[78] = encoded;
        PetStatEventResult result = {};
        result.values.requestedRoute = 2;
        const auto before = result.values;
        assert(settleEventLinks(&f.sd, f.data.events, config, before, result, 0, false, 0));
        assert(result.values.requestedRoute == (encoded ? encoded - 1 : 2));
    }
}

void testPendingChoiceDuringCatchUp()
{
    EventFixture f;
    auto &e = f.data.events;
    e.linkCount = 3;
    auto &b = f.bytes;
    // Daily node 0 chooses node 1 on day one and ordinary node 2 afterwards.
    b[12] = 2;
    b[18] = b[19] = 255;
    b[20] = 1;
    b[24] = 9;
    b[79] = b[25] = 2;
    b[26] = 1;
    b[78] = b[28] = 3; // Options are nodes 3 and 4, with no prelude.
    b[68] = 2;
    b[160] = 1;
    b[164] = 1;
    b[168] = 2;
    b[181] = 2;
    b[184] = 1;
    for (int i = 2; i <= 4; ++i)
    {
        b[60 + 12 * i + 4] = i - 2;
        b[60 + 12 * i + 10] = 1;
        b[200 + 4 * (i - 2)] = 5;
        b[202 + 4 * (i - 2)] = 80;
    }
    assert(f.game.setup_game());
    f.game.startStartupAnimation();
    f.game.synchronizeTime(0);
    f.game.loop_game();
    f.game.synchronizeTime(4);
    f.game.synchronizeTime(4);
    assert(f.pet.stageDays() == 1 && f.data.savedPet.progress().options == 2);
    f.game.loop_game();
    f.game.synchronizeTime(100);
    assert(f.pet.stageDays() == 1 && f.pet.progress().options == 2);
    f.game.OnRightKey();
    f.game.OnConfirmKey();
    assert(!f.pet.progress().options && !f.data.savedPet.progress().options);
    f.game.synchronizeTime(100);
    assert(f.pet.stageDays() == 2);
}

void testStartupWriteFailure(bool following)
{
    EventFixture f;
    f.data.commandAction = true;
    f.data.events.startupActionPlusOne = 1;
    f.data.events.startupFollowing = following;
    f.bytes[12] = 10; // Repeat action zero.
    assert(f.game.setup_game());
    f.data.failSaveAt = f.data.saves + (following ? 2 : 1);
    f.game.startStartupAnimation();
    for (int i = 0; i < 8 && f.game.isReady(); ++i) f.step();
    assert(!f.game.isReady());
    assert(f.data.savedPet.startupActionStarted() == following);
    assert(f.data.savedPet.startupCursor() == 0);
    assert(f.data.savedPet.customStat(0) == (following ? 8 : 2));
    Pet restored;
    Game reboot(restored, f.storage, f.renderer, f.resources, f.appearance);
    assert(reboot.setup_game());
    reboot.startStartupAnimation();
    for (int i = 0; i < 8; ++i) { hostMillis += 500; reboot.loop_game(); }
    assert(reboot.isReady() && restored.customStat(0) == 8);
    assert(f.data.savedPet.startupActionStarted() && f.data.savedPet.startupCursor() == following);
}

void testActionBeforeDayReset()
{
    EventFixture f;
    RuntimeContract fixture = {};
    f.data.commandFixture = &fixture;
    auto &config = fixture.behavior;
    config.manualDays = true;
    config.statCount = 2;
    config.stats[0] = {true, 2, 0, 10, 0};
    config.stats[1] = {true, 0, 0, 10, 0};
    config.actionCount = config.actionOutcomeCount = config.actionEffectCount = 1;
    auto &action = config.actions[0];
    action.active = action.effectsAfterPlayback = action.advanceDayAfterPlayback = true;
    action.mode = PetBehaviorActionMode::Standard;
    action.outcomeCount = 1;
    config.actionOutcomes[0].animationPlayback = {{1, 1, 1}, 1};
    config.actionOutcomes[0].effectCount = 1;
    config.actionEffects[0] = {0, PetBehaviorEffectOperation::Set, 8};
    config.dayResetCount = 1;
    config.dayResets[0] = {0, PetBehaviorEffectOperation::Set, 0};
    f.data.events.startupActionPlusOne = 1;
    f.data.events.linkCount = 2;
    auto &b = f.bytes;
    b[12] = 8; // Action branch without a linked cutscene.
    b[18] = b[19] = 255;
    b[68] = b[69] = 1;
    b[164] = 1;
    b[180] = 16; // Energy == 8.
    b[181] = 2;
    b[184] = 8;
    b[220] = 1; // Reward one coin.
    b[221] = static_cast<uint8_t>(PetBehaviorEffectOperation::Change);
    b[224] = 1;
    assert(f.game.setup_game());
    f.game.startStartupAnimation();
    for (int i = 0; i < 10; ++i) f.step();
    assert(f.game.isReady() && f.pet.stageDays() == 1);
    assert(f.pet.customStat(0) == 0 && f.data.savedPet.customStat(1) == 1);
}
