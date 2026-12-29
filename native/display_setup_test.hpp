#pragma once

// Called only by --check, with a private INI and synthetic, zero-area displays.
void checkDisplaySetups(const std::filesystem::path &dir, auto expect) {
    ini = (dir / L"setups.ini").wstring();
    bool transparent = shades.transparentTest;
    shades.transparentTest = true;
    auto reset = [] {
        screens.clear();
        seen.clear();
        levels.clear();
        paused.clear();
        savedShade.clear();
        savedLight.clear();
        preferredDisplay.clear();
        message.clear();
        selected = 0;
        profile = -1;
        profiled.clear();
        scheduledSlots.clear();
        idle = autoIdle = profiles = schedule = shadesDirty = false;
        setup = {};
        hidden = 0;
        view = {};
        KillTimer(window, 4);
        KillTimer(window, 8);
        KillTimer(window, saveRetryTimer);
    };
    reset();
    Display book{};
    book.key = L"DISPLAY\\Book\\Panel";
    book.name = L"Built-in display";
    book.identified = book.internal = true;
    book.hdr = Hdr::Unsupported;
    book.order = 1000;
    Display desk = book;
    desk.key = L"DISPLAY\\Desk\\Monitor";
    desk.name = L"Desk monitor";
    desk.primary = true;
    desk.internal = false;
    desk.range[Light].value = 77;
    Display tv = desk;
    tv.key = L"DISPLAY\\Room\\TV";
    tv.name = L"Living room TV";
    tv.primary = false;
    auto put = [](const wstring &section, const wchar_t *key, const wchar_t *value) {
        return WritePrivateProfileString(section.c_str(), key, value, ini.c_str()) != FALSE;
    };
    expect(put(book.key, L"Shade", L"22") && put(book.key, L"FollowWindows", L"1") &&
               put(book.key, L"WindowsLevel", L"40") && put(book.key, L"DimOffset", L"-7") &&
               put(book.key, L"Shade2", L"62") && put(desk.key, L"Shade", L"81") &&
               put(L"Dimmer", L"Link", L"1"), "seed legacy main, external and linking preferences");
    restoreSaved({book, desk});
    auto dockKey = screens[1].dimKey();
    expect(setup.mainKey == book.key && mainShade() == 53 && shadeFor(screens[1]) == 0 &&
               !view.linked && offerDim(), "Book wins over Windows primary, external starts clear and unlinked");
    bool targets = true;
    for (hidden = 0; hidden < (1 << Parts); ++hidden)
        for (bool hdr : {false, true}) {
            layout(hdr, false, true, true);
            auto b = boxes[InheritDim];
            targets &= bool(b.w) == shown(Extra);
            if (!b.w)
                continue;
            int end = 28 + sliderSpan(Shade);
            int y = b.y + b.h / 2;
            targets &= hit(b.x + 16, y) == InheritDim && hit(end, y) == Shade &&
                       sliderValue(28, maxShade, Shade) == 0 && sliderValue(end, maxShade, Shade) == maxShade &&
                       !valueHit(Shade, end, y) && sliderSpan(Shade) + 40 == sliderSpan(Brightness);
            if (shown(SliderPercentages))
                targets &= valueHit(Shade, 280, boxes[Shade].y + 10);
        }
    expect(targets, "setup question and full shade range coexist in all 32768 appearance and SDR layouts");
    hidden = 0;
    auto capture = [&](const wchar_t *name) {
        arrange();
        Bitmap bitmap(width, height);
        {
            Graphics g(&bitmap);
            render(g, view, 1);
        }
        CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        return bitmap.Save(name, &png, nullptr) == Ok;
    };
    view.light = false;
    expect(capture(L"Dimmer-new-setup.png") && boxes[InheritDim].w && view.shade == 53,
           "question available while main display is selected");
    view.focus = Shade;
    SendMessage(window, WM_KEYDOWN, VK_TAB, 0);
    expect(view.focus == InheritDim, "Tab from Extra dim reaches setup question");
    view.focus = None;
    selected = 1;
    view.light = true;
    hidden = slimMask | (1 << SliderTitles);
    expect(capture(L"Dimmer-new-slim.png") && view.shade == 0, "slim setup question renders beside clear slider");
    hidden |= 1 << SliderPercentages;
    expect(capture(L"Dimmer-new-bare.png"), "title-free setup question without percentages");
    hidden = 0;
    idle = true;
    preset(2, true);
    expect(effectiveShade(screens[1]) == 0 && levels[dockKey] == 0 && screens[1].range[Light].value == 77 &&
               requests.empty(), "idle, schedule and app presets skip unanswered displays including hardware");
    idle = false;
    auto stale = dimOffer();
    applyDimChoice(0, stale);
    ++stale.scan;
    applyDimChoice(IDYES, stale);
    persist();
    expect(offerDim() && !shadeFor(screens[1]) &&
               !GetPrivateProfileInt(dockKey.c_str(), L"Mode", 0, ini.c_str()),
           "ignoring, dismissing or answering a stale prompt cannot opt in");
    view.focus = InheritDim;
    refreshView();
    expect(view.note == L"Displays changed. Choose again.", "a focused question keeps the expired prompt notice visible");
    view.focus = None;
    auto oldDock = dimOffer();
    restoreKnown({book, tv});
    applyDimChoice(IDYES, oldDock);
    expect(offerDim() && generation == oldDock.scan && !shadeFor(screens[1]),
           "a prompt cannot dim a different dock during fast resume before the next scan");
    reset();
    setup.read(ini);
    restoreSaved({desk, book});
    expect(offerDim() && screens[0].dimKey() == dockKey && shadeFor(screens[0]) == 0 && mainShade() == 53,
           "unanswered setup survives restart and monitor reordering without dimming");
    pauseShade();
    applyDimChoice(IDYES, dimOffer());
    expect(!offerDim() && !shadeFor(screens[0]) && chosenShade(screens[0]) == 53 && !screens[0].follow,
           "inherit copies the effective Windows shade without resuming or faking a backlight");
    pauseShade();
    toggleLink();
    reset();
    setup.read(ini);
    restoreSaved({book, desk});
    expect(!offerDim() && view.linked && shadeFor(screens[1]) == 53 && screens[1].automatic(),
           "confirmed choice and link setting persist for this setup");
    preset(2, true);
    expect(shadeFor(screens[1]) == 62 && requests.empty() && screens[1].range[Light].value == 77,
           "inherited preset uses main shade override without a DDC write");
    screens[0].windowsLevel = 30;
    restoreKnown({desk});
    expect(offerDim() && !view.linked && shadeFor(screens[0]) == 0 && mainShade() == 63 &&
               screens[0].dimKey() != dockKey, "closing the Book starts a separate, clear external-only setup");
    reset();
    setup.read(ini);
    restoreSaved({desk});
    expect(mainShade() == 63 && setup.mainKey == book.key, "offline main reading and offset survive restart");
    expect(!canMakeMain(), "a closed Book cannot be replaced by an external monitor");
    applyDimChoice(IDNO, dimOffer());
    restoreKnown({desk});
    idle = true;
    expect(!offerDim() && effectiveShade(screens[0]) == 0 && !screens[0].automatic(),
           "explicit No keeps defaults and dismisses the question for this setup");
    idle = false;
    clearShade();
    restoreKnown({book});
    expect(mainShade() == 63 && screens[0].follow && screens[0].dimOffset == -7 && !offerDim(),
           "clearing an external-only setup preserves the Book on return");
    Display mirror = book;
    mirror.clone = true;
    mirror.mirror = L"|Book|TV";
    restoreKnown({mirror});
    expect(offerDim() && !shadeFor(screens[0]) && !screens[0].follow && screens[0].dimKey() != book.key,
           "a mirror reusing the Book ID starts clear");
    arrange();
    int y = boxes[Shade].y + 44;
    SendMessage(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(162, y));
    arrange();
    bool atHalf = shadeFor(screens[0]) == 45 && boxes[InheritDim].w;
    SendMessage(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(296, y));
    bool atEnd = shadeFor(screens[0]) == maxShade;
    SendMessage(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(76, y));
    SendMessage(window, WM_LBUTTONUP, 0, MAKELPARAM(76, y));
    arrange();
    expect(atHalf && atEnd && shadeFor(screens[0]) == 16 && !boxes[InheritDim].w,
           "first drag keeps its range until release, then dismisses the question");
    restoreKnown({book, desk, tv});
    expect(mainShade() == 63 && !shadeFor(screens[1]) && !shadeFor(screens[2]) && offerDim() && !view.linked,
           "new three-screen setup inherits neither mirror nor two-screen dimming");
    selected = 1;
    adjust(Shade, 24);
    applyDimChoice(IDYES, dimOffer());
    expect(shadeFor(screens[1]) == 24 && !screens[1].automatic() && shadeFor(screens[2]) == 63 &&
               mainShade() == 63, "inherit affects only pending screens, preserving manual choices and main");
    Job scanResult{generation, {}};
    scanResult.result = {tv, desk, book};
    complete(scanResult);
    expect(!offerDim() && shadeFor(screens[0]) == 63 && shadeFor(screens[1]) == 24 && mainShade() == 63,
           "full hardware scan agrees with fast restore after reordering");
    restoreKnown({mirror});
    expect(shadeFor(screens[0]) == 16 && !offerDim(), "manual mirror choice returns independently");
    restoreKnown({book, desk});
    expect(view.linked && mainShade() == 63 && shadeFor(screens[1]) == 62,
           "original dock and main settings return without cross-setup changes");
    Display unknown = desk;
    unknown.identified = false;
    Job changed{generation, {}};
    changed.probe = true;
    changed.serial = serial;
    changed.result = {unknown};
    complete(changed);
    expect(scanning && !shadeFor(screens[0]) && !screens[0].automatic() && shades.windows.empty(),
           "a probe finding an unknown replacement removes stale shades before hardware replies");
    worker.cancel(++generation);
    scanning = false;
    reset();
    ini = (dir / L"desktop.ini").wstring();
    restoreSaved({tv, desk});
    selected = 1;
    adjust(Shade, 44);
    restoreKnown({tv});
    restoreKnown({desk, tv});
    expect(setup.mainKey == desk.key && mainShade() == 44 && !shadeFor(screens[1]),
           "desktop main survives replacement, reconnect and selector order");
    screens[0].range[Light].value = -1;
    changeProfile(2);
    bool protectedPeer = mainShade() == 55 && !shadeFor(screens[1]) && requests.empty();
    selected = 1;
    adjust(Shade, 17);
    restoreKnown({tv});
    changeProfile(-1);
    restoreKnown({desk, tv});
    expect(protectedPeer && mainShade() == 44 && shadeFor(screens[1]) == 17 && requests.empty(),
           "app profile ending while undocked restores main and keeps independent external edits");
    restoreKnown({desk, desk});
    expect(!screens[0].automatic() && !screens[1].automatic() && shades.windows.empty(),
           "duplicate monitor IDs cannot reuse the main display's shade");
    restoreKnown({desk});
    expect(mainShade() == 44, "main shade survives an ambiguous scan");
    DisplaySetup retry;
    vector<Display> one{desk};
    bool failed = !retry.assign(one, (dir / L"missing" / L"retry.ini").wstring());
    auto file = (dir / L"retry.ini").wstring();
    bool written = retry.assign(one, file);
    DisplaySetup reloaded;
    reloaded.read(file);
    expect(failed && written && reloaded.mainKey == desk.key, "failed main identity save retries on rescan");
    reset();
    ini = (dir / L"resume.ini").wstring();
    restoreSaved({book});
    adjust(Shade, 31);
    view.focus = Shade;
    SendMessage(window, WM_KEYDOWN, '6', 0);
    SendMessage(window, WM_KEYDOWN, '5', 0);
    bool typed = editing == Shade && digits == L"65";
    Job oldScan{generation, {}};
    oldScan.result = {book};
    resumeDisplays({desk});
    SendMessage(window, WM_KEYDOWN, VK_RETURN, 0);
    expect(typed && editing == None && digits.empty() && offerDim() && !shadeFor(screens[0]),
           "typed shade cannot be applied to a new external screen before the scan finishes");
    complete(oldScan);
    expect(scanning && screens.size() == 1 && screens[0].key == desk.key && offerDim() &&
               !shadeFor(screens[0]) && mainShade() == 31,
           "late scan from before resume cannot put the main shade back over a new external screen");
    scanning = false;
    reset();
    setup.read(ini, [] { return DisplayTopology{{}, true}; });
    restoreSaved({desk});
    expect(!canMakeMain() && offerDim() && mainShade() == 31,
           "a known built-in panel stays protected even without Windows follow or an active internal path");
    reset();
    ini = (dir / L"unknown.ini").wstring();
    unknown.key = L"\\\\.\\DISPLAY8";
    auto inventory = [](vector<Display> list) {
        Job job{generation, {}};
        job.result = std::move(list);
        complete(job);
    };
    inventory({book, unknown, tv});
    selected = 1;
    adjust(Shade, 40);
    selected = 2;
    adjust(Shade, 24);
    auto temporary = screens[1].dimKey();
    inventory({book, unknown, tv});
    expect(shadeFor(screens[1]) == 40 && shadeFor(screens[2]) == 24 && !screens[2].automatic() &&
               !GetPrivateProfileInt(temporary.c_str(), L"Shade", 0, ini.c_str()),
           "manual dimming survives unidentified monitor retries without persisting temporary IDs");
    pauseShade();
    inventory({tv, unknown, book});
    expect(!shadeFor(screens[1]) && chosenShade(screens[1]) == 40 && chosenShade(screens[0]) == 24,
           "reordered retries preserve paused temporary levels");
    unknown.work.right = 10;
    inventory({tv, unknown, book});
    expect(!paused.empty() && !chosenShade(screens[1]) && !chosenShade(screens[0]),
           "a changed layout cannot reuse a temporary shade while paused");
    pauseShade();
    selected = 1;
    adjust(Shade, 40);
    inventory({book});
    inventory({tv, unknown, book});
    expect(!shadeFor(screens[1]) && !offerDim(), "recycled display number starts clear after a disconnect");

    // Lose the entire settings directory, including during a scan and a dock change.
    reset();
    ini = (dir / L"writes.ini").wstring();
    auto writable = ini;
    auto panel = book;
    panel.instance = L"internal";
    panel.windowsLevel = 60;
    restoreSaved({panel, desk});
    setFollow(screens[0], true);
    auto external = screens[1].dimKey();
    ini = (dir / L"missing" / L"writes.ini").wstring();
    adjust(Shade, 58);
    selected = 1;
    adjust(Shade, 27);
    persist();
    bool queued = !setup.pending.empty() && KillTimer(window, saveRetryTimer);
    inventory({panel, desk});
    expect(queued && screens[0].follow && screens[0].dimOffset == 18 && mainShade() == 58,
           "an unsaved Windows offset survives a scan while the settings file is unavailable");
    expect(!offerDim() && screens[1].choice == DimChoice::Manual && shadeFor(screens[1]) == 27,
           "an unsaved manual choice survives a scan without restoring the setup question");
    setFollow(screens[0], false);
    selected = 1;
    adjust(Shade, 32);
    inventory({panel, tv});
    expect(!screens[0].follow && offerDim() && shadeFor(screens[1]) == 0 &&
               screens[1].dimKey() != external && !setup.pending.empty(),
           "failed follow change survives and outstanding writes never dim another dock");
    inventory({});
    ini = writable;
    SendMessage(window, WM_TIMER, saveRetryTimer, 0);
    expect(setup.pending.empty() && GetPrivateProfileInt(book.key.c_str(), L"DimOffset", 0, ini.c_str()) == 18 &&
               !GetPrivateProfileInt(book.key.c_str(), L"FollowWindows", 1, ini.c_str()) &&
               GetPrivateProfileInt(external.c_str(), L"Mode", 0, ini.c_str()) == 1 &&
               GetPrivateProfileInt(external.c_str(), L"Shade", 0, ini.c_str()) == 32,
           "retry saves the latest changes under the original sections with all displays disconnected");
    reset();
    setup.read(ini);
    restoreSaved({panel, desk});
    expect(!screens[0].follow && !offerDim() && shadeFor(screens[1]) == 32,
           "recovered settings survive restart and reconnect");

    reset();
    ini = (dir / L"preview.ini").wstring();
    setup.mainKey = book.key;
    setup.desktop = false;
    put(book.key, L"Shade", L"29");
    restoreSaved({desk});
    auto preview = dimOffer();
    bool untouched = !levels.contains(book.key) && preview.shade == 29;
    pauseShade();
    preview = dimOffer();
    expect(untouched && !paused.contains(book.key) && preview.shade == 29,
           "previewing a closed panel leaves the active and paused snapshots unchanged");
    pauseShade();
    put(book.key, L"Shade", L"42");
    inventory({book, desk});
    expect(mainShade() == 42 && offerDim() && !shadeFor(screens[1]),
           "returning panel reads a newer saved shade after an unanswered preview");

    auto offer = dimOffer();
    dragging = Shade;
    SendMessage(window, WM_DEVICECHANGE, DBT_DEVNODES_CHANGED, 0);
    SendMessage(window, WM_TIMER, 12, 0);
    expect(dragging == Shade && !scanning && offer.scan == generation && KillTimer(window, 12),
           "a device event defers the layout probe until the slider is released");
    dragging = None;
    Job command{generation, desk.key, Light, 39};
    accept(command, 192);
    requests[{desk.key, Light}] = 11;
    SendMessage(window, WM_DEVICECHANGE, DBT_DEVICEARRIVAL, 0);
    expect(requests.contains({desk.key, Light}) && receiptState(192) == 0 && KillTimer(window, 12),
           "device arrival preserves an outstanding hardware command");
    requests.clear();
    receipts.erase(192);
    menuOpen = true;
    SendMessage(window, WM_DEVICECHANGE, DBT_DEVICEREMOVECOMPLETE, 0);
    menuOpen = false;
    bool scheduled = KillTimer(window, 12);
    Job same{generation, {}};
    same.probe = true;
    same.serial = serial;
    same.result = {book, desk};
    complete(same);
    applyDimChoice(IDYES, offer);
    expect(scheduled && !scanning && generation == offer.scan && !offerDim() && shadeFor(screens[1]) == 42,
           "a device notification with the same layout leaves the inheritance prompt valid");

    reset();
    ini = (dir / L"schedule.ini").wstring();
    restoreSaved({book, desk});
    applyDimChoice(IDYES, dimOffer());
    schedule = true;
    // Exercise the timer path regardless of the host's local time.
    int hours[] = {times[0], times[1], times[2]};
    int minutes[] = {startMinutes[0], startMinutes[1], startMinutes[2]};
    bool wasSolar = solar;
    solar = false;
    startMinutes[0] = startMinutes[1] = startMinutes[2] = 0;
    times[0] = times[1] = times[2] = 0;
    tick();
    restoreKnown({book});
    times[1] = times[2] = 24;
    tick();
    adjust(Shade, 17);
    restoreKnown({book, desk});
    bool night = shadeFor(screens[1]) == 55;
    tick();
    expect(night && mainShade() == 17 && !shadeFor(screens[1]) && requests.empty(),
           "a returning inherited screen catches up to day without resetting the main or writing hardware");
    restoreKnown({desk});
    times[1] = times[2] = 0;
    tick();
    bool clear = offerDim() && !shadeFor(screens[0]);
    restoreKnown({book, desk});
    tick();
    expect(clear && mainShade() == 55 && shadeFor(screens[1]) == 55 && requests.empty(),
           "main and inherited displays catch up to night while unanswered setups stay clear");
    restoreKnown({book, tv});
    selected = 0;
    adjust(Shade, 31);
    applyDimChoice(IDYES, dimOffer());
    tick();
    expect(shadeFor(screens[1]) == 31 && requests.empty(), "Yes holds its promised shade until the next schedule slot");
    times[1] = times[2] = 24;
    tick();
    expect(!shadeFor(screens[1]) && requests.empty(), "the next boundary applies the schedule after Yes");
    for (int i = 0; i < 3; ++i) {
        times[i] = hours[i];
        startMinutes[i] = minutes[i];
    }
    solar = wasSolar;

    reset();
    ini = (dir / L"profile.ini").wstring();
    restoreSaved({book, desk});
    adjust(Shade, 10);
    auto priorProfile = dimOffer();
    changeProfile(2);
    applyDimChoice(IDYES, priorProfile);
    expect(offerDim() && !shadeFor(screens[1]) && message == L"App profile changed. Choose again.",
           "a profile change during confirmation leaves the external display clear");
    applyDimChoice(IDYES, dimOffer());
    bool temporaryProfile = shadeFor(screens[1]) == 55 &&
                            GetPrivateProfileInt(screens[1].dimKey().c_str(), L"Shade", 0, ini.c_str()) == 10;
    changeProfile(-1);
    expect(temporaryProfile && mainShade() == 10 && shadeFor(screens[1]) == 10,
           "Yes during an app profile copies the active level but saves the unmodified main baseline");
    restoreKnown({book});
    changeProfile(1);
    adjust(Shade, 37);
    restoreKnown({book, desk});
    changeProfile(1);
    bool caughtUp = mainShade() == 37 && shadeFor(screens[1]) == 20;
    changeProfile(-1);
    expect(caughtUp && mainShade() == 10 && shadeFor(screens[1]) == 10 && requests.empty(),
           "a returning inherited screen joins the active app profile once and restores its own baseline");

    reset();
    ini = (dir / L"replacement.ini").wstring();
    setup.discover({});
    one = {desk};
    setup.assign(one, ini, [] { return DisplayTopology{}; });
    bool held = setup.mainKey.empty() && !one[0].automatic();
    setup.assign(one, ini, [] { return DisplayTopology{{}, true}; });
    expect(held && !setup.retryDiscovery && setup.mainKey == desk.key && one[0].choice == DimChoice::Main,
           "first-launch topology failure recovers the desktop main on a later successful query");
    restoreSaved({desk});
    adjust(Shade, 39);
    restoreKnown({tv});
    bool replaceable = canMakeMain() && offerDim() && setup.mainKey == desk.key;
    adjust(Shade, 17);
    makeMain(tv.key, generation + 1);
    bool rejected = setup.mainKey == desk.key;
    makeMain(tv.key, generation);
    expect(replaceable && rejected && setup.mainKey == tv.key && mainShade() == 17 && !canMakeMain(),
           "only an explicit current choice can replace a disconnected desktop main");
    reset();
    setup.read(ini);
    restoreSaved({tv, desk});
    expect(setup.mainKey == tv.key && mainShade() == 17 && !shadeFor(screens[1]) && offerDim() &&
               GetPrivateProfileInt(desk.key.c_str(), L"Shade", 0, ini.c_str()) == 39 && requests.empty(),
           "replacement survives restart and preserves the old main section without auto-dimming it as a peer");
    reset();
    followTimer();
    KillTimer(window, 11);
    recoveryStep = 0;
    knownHardware.clear();
    shades.clear();
    shades.transparentTest = transparent;
}
