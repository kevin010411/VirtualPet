// Reuse EventFixture so storage faults reach the production Game and PetSession.
// This probe captures the renderer argument, not pixels on a physical LCD.
int runFaultScenarios()
{
    int failures = 0;
    std::string labels[5];
    const char *cases[] = {"read save", "write first save", "preview outfit", "runtime", "startup write"};
    for (int i = 0; i < 5; ++i)
    {
        EventFixture f;
        auto &d = f.data;
        d.events = {};
        d.readFailed = i == 0;
        d.saveSucceeds = i != 1;
        d.initialLoadSucceeds = i != 3;
        if (i == 2)
        {
            d.hasSave = true;
            d.savedPet.setDefaultState(123);
            assert(d.savedPet.setSpeciesSlot(2));
            assert(d.savedPet.setOutfitSlot(1));
            d.previewSucceeds = false;
        }
        if (i == 4)
        {
            d.commandAction = true;
            d.events.startupActionPlusOne = 1;
            assert(f.game.setup_game());
            d.failSaveAt = d.saves + 1;
            f.game.startStartupAnimation();
            for (int n = 0; n < 8 && f.game.isReady(); ++n) f.step();
        }
        else assert(!f.game.setup_game());
        assert(!f.game.isReady() && d.resourceShows > 0);
        if (i == 0 || i == 2 || i == 3) assert(d.saves == 0);
        labels[i] = d.lastShownResource;
        printf("[TRACE] %-17s stopped, save attempts=%d, resource='%s'\n",
               cases[i], d.saves, labels[i].c_str());
        if (labels[i].empty()) ++failures;
        if (i == 2) assert(labels[i] == "saved outfit");
        if (i == 4) assert(labels[i] == "startup save A");
        for (int j = 0; j < i; ++j)
            if (labels[i] == labels[j]) ++failures;
    }
    printf("[%s] distinct, nonempty hints for five injected faults\n", failures ? "FAIL" : "PASS");
    {
        EventFixture start;
        start.data.commandAction = true;
        start.data.events.startupActionPlusOne = 1;
        assert(start.game.setup_game());
        start.data.attemptedSlot = 'B';
        start.data.failSaveAt = start.data.saves + 1;
        start.game.startStartupAnimation();
        for (int n = 0; n < 8 && start.game.isReady(); ++n) start.step();
        assert(!start.game.isReady() && !strcmp(start.data.lastShownResource, "startup save B"));
    }
    {
        EventFixture idle;
        idle.data.events = {};
        assert(idle.game.setup_game());
        idle.game.synchronizeTime(0);
        idle.game.synchronizeTime(2);
        idle.data.attemptedSlot = 'B';
        idle.data.saveSucceeds = false;
        hostMillis = 65530;
        idle.game.synchronizeTime(4);
        assert(!strcmp(idle.data.lastShownResource, "NOT SAVED B"));
        const int draws = idle.data.playbackDraws;
        hostMillis += 1199;
        idle.game.loop_game();
        assert(idle.data.playbackDraws == draws);
        ++hostMillis;
        idle.game.loop_game();
        assert(idle.data.playbackDraws > draws);
    }
    puts("[PASS] B slot startup and idle warnings, redraw after 1200 ms across timer wrap");

    EventFixture f;
    auto &d = f.data;
    d.events = {};
    assert(f.game.setup_game());
    f.game.synchronizeTime(0);
    f.game.synchronizeTime(1000);
    assert(f.pet.stageDays() == 1 && f.game.hasPendingTime());
    for (int i = 0; i < 300; ++i)
    {
        const int saved = d.saves, messages = d.resourceShows;
        d.saveSucceeds = i%3 == 0;
        f.game.enterLowBattery();
        assert(d.saves == saved + 1);
        d.saveSucceeds = i%3 != 2;
        f.game.endBatteryAnimation();
        assert(f.game.isReady() && d.saves == saved + 1 + (i%3 != 0));
        assert(d.resourceShows == messages + (i%3 == 2));
        if (i%3 == 2) assert(strcmp(d.lastShownResource,"pet state") == 0);
    }
    puts("[PASS] 300 low-battery cycles during pending time: immediate, retry, both failed");
    for (bool batch : {false, true})
    {
        EventFixture run;
        auto &data = run.data;
        data.events = {};
        assert(run.game.setup_game());
        run.game.synchronizeTime(0);
        const int before = data.saves, shown = data.resourceShows;
        data.saveSucceeds = false;
        for (unsigned day = 1; day <= 60; ++day)
            run.game.synchronizeTime(batch ? 120 : day * 2);
        assert(run.pet.stageDays() == 60 && run.game.isReady());
        assert(data.saves > before && data.savedPet.stageDays() == 0);
        const int hints = data.resourceShows - shown;
        printf("[%s] %s save, RAM day=60, disk day=0, failed writes=%d, warnings=%d\n",
               hints ? "PASS" : "FAIL", batch ? "batch" : "periodic", data.saves-before, hints);
        if (!hints) ++failures;
        assert(hints == 1 && !strcmp(data.lastShownResource, "NOT SAVED A"));
        data.saveSucceeds = true;
        for (unsigned day = 61; day <= 64; ++day)
        {
            run.game.synchronizeTime(day*2);
            const unsigned disk = data.savedPet.stageDays();
            printf("[TRACE] %s recovered, day=%u, disk=%u\n", batch ? "batch" : "periodic", day, disk);
            assert(run.pet.stageDays() == day && disk <= day);
            if (day >= 62) assert(disk >= day-1);
        }
        data.saveSucceeds = false;
        run.game.synchronizeTime(130);
        assert(data.resourceShows == shown+2);
    }
    puts("[PASS] periodic and batch writes recovered and reported a subsequent failure");
    {
        EventFixture run;
        run.data.events = {};
        SessionClock session;
        assert(run.game.setup_game());
        run.game.synchronizeTime(session.update(0, true, 1000, 1));
        run.game.synchronizeTime(session.update(100, true, 900, 1));
        for (int i = 0; i < 60; ++i)
        {
            run.game.synchronizeTime(session.update(1000, true, 1001, 1));
            if (!run.game.hasPendingTime()) break;
        }
        const auto days = run.pet.stageDays();
        const auto disk = run.data.savedPet.stageDays();
        const bool ok = !days && !disk && !run.game.hasPendingTime();
        printf("[%s] 1 s including transient RTC rollback: game day=%u, saved day=%u, warnings=%d\n",
               ok ? "PASS" : "FAIL", unsigned(days), unsigned(disk), run.data.resourceShows);
        if (!ok) ++failures;
    }
    return failures ? 1 : 0;
}
