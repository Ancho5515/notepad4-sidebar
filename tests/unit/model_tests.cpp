#include "model.h"

#include <cstdlib>
#include <iostream>

using namespace sidebar;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main() {
    const Rect secondary{-1920, -80, -40, 1000};
    for (const auto [dpi, px] : {std::pair{96, 200}, {120, 250}, {144, 300}, {192, 400}}) {
        const auto panes = splitLayout(secondary, std::nullopt, 200, dpi);
        expect(panes.sidebar == Rect{-1920, -80, -1920 + px, 1000}, "DIP width on negative monitor");
        expect(panes.editor == Rect{-1920 + px, -80, -40, 1000}, "editor fills remaining work area");
    }

    const Rect editArea{-1499, -80, -40, 1000};
    const auto preview = splitPreview(editArea, 144);
    expect(preview && preview->editor == Rect{-1499, -80, -770, 1000} &&
           preview->preview == Rect{-770, -80, -40, 1000}, "preview splits an odd physical width exactly on a negative screen");
    expect(restoreEditorWidth(preview->editor, editArea.width()) == editArea, "dragging the half-width editor keeps the full floating width");
    expect(restoreEditorWidth({-1499, -80, -615, 1000}, editArea.width()) == Rect{-1499, -80, 270, 1000},
           "resizing the split editor updates the stored full editing width");
    expect(!splitPreview({0, 0, 680, 400}, 144), "avoid dividing an editor area too narrow for two panes");

    const auto narrow = splitLayout({0, 0, 380, 400}, std::nullopt, 360, 96);
    expect(narrow.sidebar.width() == 140 && narrow.editor.width() == 240, "shrink sidebar before editor");
    const auto tiny = splitLayout({0, 0, 100, 100}, std::nullopt, 200, 192);
    expect(tiny.sidebar.width() > 0 && tiny.editor.width() > 0, "tiny work area keeps both panes positive");

    const Rect normal{100, 120, 900, 620};
    const Rect primary{0, 0, 1600, 860};
    GroupGeometry group{normal};
    group.mode = LayoutMode::FillWorkArea;
    expect(group.panes(primary, 200, 96).editor == Rect{200, 0, 1600, 860}, "logical maximize");
    group.minimized = true;
    expect(group.panes(primary, 200, 96).editor == Rect{200, 0, 1600, 860}, "minimize preserves layout mode");
    group.minimized = false;
    group.mode = LayoutMode::Floating;
    expect(group.panes(primary, 200, 96).editor == Rect{300, 120, 900, 620}, "restore preserves floating placement");
    expect(fit({-1300, 100, -500, 600}, primary, 400, 220) == Rect{0, 100, 800, 600}, "recover removed monitor");
    expect(fromEditor({-1550, 20, -300, 900}, secondary, 200, 144) == Rect{-1850, 20, -300, 900}, "derive group from dragged editor at target DPI");

    const auto margin = frameInsets({-307, 10, 818, 620}, {-300, 10, 810, 613});
    expect(outerFor({-900, 0, -10, 600}, margin) == Rect{-907, 0, -2, 607}, "visible frame compensation at negative coordinates");
    expect(placementToScreen({55, 60, 855, 660}, {0, 0, 1600, 900}, {50, 28, 1600, 900}) == Rect{105, 88, 905, 688}, "workspace offset only, not monitor origin");

    expect(eventTime(90, 101) == 90 && eventTime(101, 101) == 101, "register and compare events on one clock");
    expect(eventTime(0xfffffffdu, 0x100000002) == 0xfffffffdu && eventTime(2, 0x100000002) == 0x100000002,
           "queued events retain ordering across tick wrap");
    expect(eventTime(0x90000001, 0x190000006) > 0x100000010, "long-running member still receives new events");
    RetryBudget retries;
    expect(retries.take(100) && retries.take(300) && retries.take(700), "three corrective submissions");
    expect(!retries.take(900) && retries.take(1100), "conflict limit and recovery after quiet period");
}
