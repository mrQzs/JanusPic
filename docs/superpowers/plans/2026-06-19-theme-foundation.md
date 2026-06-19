# Theme Foundation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the JanusPic theme engine — an oklch→sRGB color pipeline, a design-token table, a QSS+QPalette generator, a runtime-switchable `ThemeService`, an Appearance menu, and bundled design fonts — so every later UI plan consumes one source of truth for color/typography.

**Architecture:** Pure, unit-testable logic (oklch conversion, token table, QSS string + QPalette builders) lives in `janus-core` (links `Qt6::Gui` only). The cross-module vocabulary (`ThemeMode`, `ThemeAccent`, `ThemeToken`, `IThemeService`) is header-only in `janus-plugin-sdk` so plugins can query it. The concrete `ThemeService` (touches `qApp`, fonts, config, event bus) lives in `janus-ui`. `main.cpp` constructs it, registers it into the `ServiceLocator`, and applies the theme before `window.show()`. Theme changes broadcast on the existing `IEventBus` under topic `theme.changed`.

**Tech Stack:** C++20, Qt 6.10.1 Widgets (MSVC), CMake 3.28, QtTest. Design source of truth: `design_handoff_januspic/tokens.css`. Fonts: Space Grotesk, Noto Sans SC, JetBrains Mono (all SIL OFL).

**Build/test baseline (pre-configured):**
- Build all: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- Build one target: append `--target <tName>` (a new `add_test`/target triggers an automatic CMake reconfigure on the next build)
- Run one suite: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R <Regex> --output-on-failure`

**Conventions confirmed from the codebase:**
- Modules are SHARED libs with `WINDOWS_EXPORT_ALL_SYMBOLS OFF`; public symbols need an explicit export macro (`JANUS_CORE_API`, `JANUS_UI_API`). Header-only interfaces (e.g. `IAutoEnhanceService.h`) carry **no** export macro.
- Services are registered into `ServiceLocator` keyed by `typeid(Iface).name()` and retrieved with `ctx->services()->get<Iface>()`.
- `IConfigStore::get(key, default)` — the concrete `ConfigStore` requires the default argument explicitly.
- ui/src private classes are tested by compiling their `.cpp` directly into the test exe; exported classes (e.g. `ThemeService`, `MainWindow`) are tested by linking `janus::janus-ui`.
- Offscreen QPA loads **zero** system fonts, but `QFontDatabase::addApplicationFont*` works offscreen.

---

## File Structure

**Created:**
- `plugin-sdk/include/janus/plugin/ThemeTypes.h` — enums `ThemeMode`, `ThemeAccent`, `ThemeToken` (header-only vocabulary).
- `plugin-sdk/include/janus/plugin/IThemeService.h` — `IThemeService` interface + `theme.changed` topic constant (header-only).
- `core/include/janus/core/OklchColor.h` + `core/src/OklchColor.cpp` — `oklchToSrgb()` pure conversion.
- `core/include/janus/core/ThemeTokens.h` + `core/src/ThemeTokens.cpp` — `tokenColor(token, mode)` token table.
- `core/include/janus/core/ThemeStyleSheet.h` + `core/src/ThemeStyleSheet.cpp` — `generateStyleSheet(mode, accent)` + `buildPalette(mode, accent)`.
- `ui/include/janus/ui/ThemeService.h` + `ui/src/ThemeService.cpp` — concrete `ThemeService : IThemeService`.
- `ui/resources/janus_theme.qrc` + `ui/resources/fonts/*.ttf` — bundled design fonts (Task 8).
- Tests: `tests/OklchColorTest.cpp`, `tests/ThemeTypesTest.cpp`, `tests/ThemeTokensTest.cpp`, `tests/ThemeStyleSheetTest.cpp`, `tests/ThemeServiceTest.cpp`, `tests/ThemeToggleE2ETest.cpp`, `tests/ThemeFontsTest.cpp`.

**Modified:**
- `plugin-sdk/CMakeLists.txt` — add the two new public headers.
- `core/CMakeLists.txt` — add `OklchColor`, `ThemeTokens`, `ThemeStyleSheet` headers + sources.
- `ui/CMakeLists.txt` — add `ThemeService` header + source, and (Task 8) the `.qrc`.
- `app/src/main.cpp` — construct/register/apply `ThemeService`.
- `ui/src/MainWindow.cpp` — Appearance submenu (Task 7).
- `tests/CMakeLists.txt` — register the seven new test targets + their env.

---

## Task 1: oklch → sRGB conversion (core)

The load-bearing primitive. QSS/`QColor` cannot parse oklch, so every token is converted at build-of-stylesheet time. Reference: Björn Ottosson's OKLab matrices; naive per-channel gamut clamp (sufficient for the in-gamut token set).

**Files:**
- Create: `core/include/janus/core/OklchColor.h`
- Create: `core/src/OklchColor.cpp`
- Create: `tests/OklchColorTest.cpp`
- Modify: `core/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/OklchColorTest.cpp`:

```cpp
#include "janus/core/OklchColor.h"

#include <QtTest/QtTest>

using janus::core::oklchToSrgb;

class OklchColorTest : public QObject {
    Q_OBJECT
private slots:
    void blackIsBlack() {
        const QColor c = oklchToSrgb(0.0, 0.0, 0.0);
        QCOMPARE(c.red(), 0);
        QCOMPARE(c.green(), 0);
        QCOMPARE(c.blue(), 0);
        QCOMPARE(c.alpha(), 255);
    }
    void whiteIsWhite() {
        const QColor c = oklchToSrgb(1.0, 0.0, 0.0);
        QCOMPARE(c.red(), 255);
        QCOMPARE(c.green(), 255);
        QCOMPARE(c.blue(), 255);
    }
    void achromaticIsNeutralGray() {
        const QColor c = oklchToSrgb(0.5, 0.0, 0.0);
        // No chroma -> R == G == B.
        QCOMPARE(c.red(), c.green());
        QCOMPARE(c.green(), c.blue());
        QVERIFY(c.red() > 0 && c.red() < 255);
    }
    void alphaIsCarriedThrough() {
        const QColor c = oklchToSrgb(0.5, 0.0, 0.0, 0.5);
        QCOMPARE(c.alpha(), 128);   // qRound(0.5 * 255) == 128
    }
    void janusCyanMatchesReference() {
        // tokens.css --janus-cyan / --accent (light): oklch(0.66 0.115 220)
        const QColor c = oklchToSrgb(0.66, 0.115, 220.0);
        QVERIFY2(qAbs(c.red()   - 27)  <= 2, qPrintable(QString::number(c.red())));
        QVERIFY2(qAbs(c.green() - 162) <= 2, qPrintable(QString::number(c.green())));
        QVERIFY2(qAbs(c.blue()  - 195) <= 2, qPrintable(QString::number(c.blue())));
    }
    void outOfGamutIsClamped() {
        const QColor c = oklchToSrgb(0.7, 0.4, 25.0);   // very saturated red, out of sRGB
        QVERIFY(c.red() >= 0 && c.red() <= 255);
        QVERIFY(c.green() >= 0 && c.green() <= 255);
        QVERIFY(c.blue() >= 0 && c.blue() <= 255);
    }
};

QTEST_APPLESS_MAIN(OklchColorTest)
#include "OklchColorTest.moc"
```

- [ ] **Step 2: Create the header + a stub impl so the test compiles but fails**

Create `core/include/janus/core/OklchColor.h`:

```cpp
#pragma once

#include "janus/core/janus_core_export.h"

#include <QColor>

namespace janus::core {

// Convert an oklch color (L in [0,1], C chroma >= 0, H hue degrees, alpha in
// [0,1]) to an 8-bit sRGB QColor. Uses Ottosson's OKLab matrices; out-of-gamut
// results are clamped per-channel.
JANUS_CORE_API QColor oklchToSrgb(double L, double C, double H, double alpha = 1.0);

}  // namespace janus::core
```

Create `core/src/OklchColor.cpp` with a deliberate stub:

```cpp
#include "janus/core/OklchColor.h"

namespace janus::core {

QColor oklchToSrgb(double, double, double, double) {
    return QColor();   // stub: forces the test red
}

}  // namespace janus::core
```

- [ ] **Step 3: Wire the source + test into CMake**

In `core/CMakeLists.txt`, add to the `_public_headers` list (after `include/janus/core/CoreContext.h`):

```cmake
    include/janus/core/OklchColor.h
```

and to the `_sources` list (after `src/CoreContext.cpp`):

```cmake
    src/OklchColor.cpp
```

In `tests/CMakeLists.txt`, append (near the other core tests):

```cmake
# UI 主题地基 · oklch → sRGB 纯转换。
add_executable(tOklchColor OklchColorTest.cpp)
target_link_libraries(tOklchColor PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME OklchColor COMMAND tOklchColor)
set_tests_properties(OklchColor PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 4: Build and run the test to verify it FAILS**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tOklchColor
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R OklchColor --output-on-failure
```
Expected: FAIL — `blackIsBlack` may pass by luck (default QColor is invalid → red()==-1, so it actually fails too); `whiteIsWhite` fails (`-1 != 255`).

- [ ] **Step 5: Implement the real conversion**

Replace the whole body of `core/src/OklchColor.cpp`:

```cpp
#include "janus/core/OklchColor.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

namespace janus::core {

namespace {
double linearToSrgb(double c) {
    c = std::clamp(c, 0.0, 1.0);
    return c <= 0.0031308 ? 12.92 * c
                          : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}
int to8bit(double linear) {
    return std::clamp(static_cast<int>(qRound(linearToSrgb(linear) * 255.0)), 0, 255);
}
}  // namespace

QColor oklchToSrgb(double L, double C, double H, double alpha) {
    const double hr = qDegreesToRadians(H);
    const double a = C * std::cos(hr);
    const double b = C * std::sin(hr);

    const double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
    const double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
    const double s_ = L - 0.0894841775 * a - 1.2914855480 * b;

    const double l = l_ * l_ * l_;
    const double m = m_ * m_ * m_;
    const double s = s_ * s_ * s_;

    const double rLin =  4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    const double gLin = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    const double bLin = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;

    const int alpha8 =
        std::clamp(static_cast<int>(qRound(std::clamp(alpha, 0.0, 1.0) * 255.0)), 0, 255);
    return QColor(to8bit(rLin), to8bit(gLin), to8bit(bLin), alpha8);
}

}  // namespace janus::core
```

- [ ] **Step 6: Build and run to verify it PASSES**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tOklchColor
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R OklchColor --output-on-failure
```
Expected: PASS (6 of 6).

- [ ] **Step 7: Commit**

```bash
git add core/include/janus/core/OklchColor.h core/src/OklchColor.cpp core/CMakeLists.txt tests/OklchColorTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): oklch->sRGB color conversion in janus-core"
```

---

## Task 2: Theme vocabulary — enums + IThemeService (plugin-sdk)

Header-only types shared by core, ui, and plugins. No export macro (matches `IAutoEnhanceService.h`).

**Files:**
- Create: `plugin-sdk/include/janus/plugin/ThemeTypes.h`
- Create: `plugin-sdk/include/janus/plugin/IThemeService.h`
- Create: `tests/ThemeTypesTest.cpp`
- Modify: `plugin-sdk/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/ThemeTypesTest.cpp`:

```cpp
#include "janus/plugin/ThemeTypes.h"
#include "janus/plugin/IThemeService.h"

#include <QtTest/QtTest>

using namespace janus::plugin;

class ThemeTypesTest : public QObject {
    Q_OBJECT
private slots:
    void modeHasTwoValues() {
        QCOMPARE(static_cast<int>(ThemeMode::Light), 0);
        QCOMPARE(static_cast<int>(ThemeMode::Dark), 1);
    }
    void accentHasTwoValues() {
        QCOMPARE(static_cast<int>(ThemeAccent::Viewer), 0);
        QCOMPARE(static_cast<int>(ThemeAccent::Editor), 1);
    }
    void tokenCountIsStable() {
        // Guard: bump this number deliberately when extending the token set.
        QCOMPARE(static_cast<int>(ThemeToken::Count), 26);
    }
    void changedTopicIsStable() {
        QCOMPARE(QString::fromLatin1(kThemeChangedTopic), QStringLiteral("theme.changed"));
    }
};

QTEST_APPLESS_MAIN(ThemeTypesTest)
#include "ThemeTypesTest.moc"
```

- [ ] **Step 2: Create `ThemeTypes.h`**

Create `plugin-sdk/include/janus/plugin/ThemeTypes.h`:

```cpp
#pragma once

// Header-only theme vocabulary shared by core (generators), ui (ThemeService),
// and plugins (querying the active theme). No export macro — consumed by value.

namespace janus::plugin {

// Light / dark surface palette.
enum class ThemeMode { Light, Dark };

// Which brand accent drives interactive elements:
//   Viewer = 青 (cyan, 看图态)   Editor = 品红 (magenta, 编辑态).
enum class ThemeAccent { Viewer, Editor };

// Design tokens (subset needed to theme the app chrome; extended by later UI
// plans). Keep `Count` last — tests assert its value to catch accidental edits.
// Source of truth: design_handoff_januspic/tokens.css.
enum class ThemeToken {
    Stage,
    StageEdge,
    Surface,
    SurfaceRaised,
    SurfaceSunken,
    SurfaceHover,
    SurfaceActive,
    Hairline,
    HairlineStrong,
    Text,
    TextMuted,
    TextFaint,
    TextOnAccent,
    AccentCyan,
    AccentCyanHover,
    AccentCyanPress,
    AccentCyanSoft,
    AccentCyanLine,
    AccentMagenta,
    AccentMagentaHover,
    AccentMagentaPress,
    AccentMagentaSoft,
    AccentMagentaLine,
    Success,
    Warning,
    Danger,
    Count   // sentinel — must stay last
};

}  // namespace janus::plugin
```

- [ ] **Step 3: Create `IThemeService.h`**

Create `plugin-sdk/include/janus/plugin/IThemeService.h`:

```cpp
#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QColor>

namespace janus::plugin {

// Event-bus topic published when the theme changes. Payload (QVariantMap):
//   "mode"   -> int (ThemeMode)   "accent" -> int (ThemeAccent)
inline constexpr const char* kThemeChangedTopic = "theme.changed";

// The active-theme query/control surface. Registered into the ServiceLocator by
// the app; plugins reach it via ctx->services()->get<IThemeService>().
// Header-only interface (no export macro), like IAutoEnhanceService.
class IThemeService {
public:
    virtual ~IThemeService() = default;

    virtual ThemeMode   mode()   const = 0;
    virtual ThemeAccent accent() const = 0;

    virtual void setMode(ThemeMode mode) = 0;
    virtual void setAccent(ThemeAccent accent) = 0;

    // Resolve a token to its sRGB value for the *current* mode.
    virtual QColor color(ThemeToken token) const = 0;
};

}  // namespace janus::plugin
```

- [ ] **Step 4: Wire headers + test into CMake**

In `plugin-sdk/CMakeLists.txt`, add to `_public_headers` (after `include/janus/plugin/IAutoEnhanceService.h`):

```cmake
    include/janus/plugin/ThemeTypes.h
    include/janus/plugin/IThemeService.h
```

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · 跨模块枚举与接口词汇（header-only）。
add_executable(tThemeTypes ThemeTypesTest.cpp)
target_link_libraries(tThemeTypes PRIVATE janus::janus-plugin-sdk Qt6::Gui Qt6::Test)
add_test(NAME ThemeTypes COMMAND tThemeTypes)
set_tests_properties(ThemeTypes PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 5: Build and run to verify it PASSES**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeTypes
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeTypes --output-on-failure
```
Expected: PASS (4 of 4). (This is a header-only task — it has no "red" implementation phase; the test is a compile + contract guard.)

- [ ] **Step 6: Commit**

```bash
git add plugin-sdk/include/janus/plugin/ThemeTypes.h plugin-sdk/include/janus/plugin/IThemeService.h plugin-sdk/CMakeLists.txt tests/ThemeTypesTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): ThemeMode/ThemeAccent/ThemeToken + IThemeService vocabulary"
```

---

## Task 3: Design-token table (core)

Maps each `ThemeToken` to its oklch literal (per mode) from `tokens.css` and resolves to sRGB via Task 1.

**Files:**
- Create: `core/include/janus/core/ThemeTokens.h`
- Create: `core/src/ThemeTokens.cpp`
- Create: `tests/ThemeTokensTest.cpp`
- Modify: `core/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/ThemeTokensTest.cpp`:

```cpp
#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <QtTest/QtTest>

using janus::core::tokenColor;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class ThemeTokensTest : public QObject {
    Q_OBJECT
private slots:
    void surfaceRaisedLightIsWhite() {
        // tokens.css light --surface-raised: oklch(1 0 0)
        const QColor c = tokenColor(ThemeToken::SurfaceRaised, ThemeMode::Light);
        QCOMPARE(c.red(), 255);
        QCOMPARE(c.green(), 255);
        QCOMPARE(c.blue(), 255);
        QCOMPARE(c.alpha(), 255);
    }
    void accentCyanLightMatchesAccentToken() {
        // AccentCyan is the light interactive accent (tokens.css --accent):
        // oklch(0.62 0.115 222) — NOT the --janus-cyan brand anchor (0.66/0.115/220).
        // Guards the table's oklch triple for this slot; oklchToSrgb is
        // independently anchored in Task 1.
        QCOMPARE(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light),
                 janus::core::oklchToSrgb(0.62, 0.115, 222.0));
    }
    void lightAndDarkSurfacesDiffer() {
        QVERIFY(tokenColor(ThemeToken::Surface, ThemeMode::Light)
                != tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void cyanAndMagentaDiffer() {
        QVERIFY(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light)
                != tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light));
    }
    void darkSoftTokenCarriesAlpha() {
        // tokens.css dark --accent-soft: oklch(0.74 0.115 220 / 0.16)
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QCOMPARE(c.alpha(), 41);   // qRound(0.16 * 255) == 41
    }
    void lightSoftTokenIsOpaque() {
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Light);
        QCOMPARE(c.alpha(), 255);
    }
    void everyTokenResolvesValid() {
        for (int i = 0; i < static_cast<int>(ThemeToken::Count); ++i) {
            const auto t = static_cast<ThemeToken>(i);
            QVERIFY2(tokenColor(t, ThemeMode::Light).isValid(),
                     qPrintable(QString("light token %1 invalid").arg(i)));
            QVERIFY2(tokenColor(t, ThemeMode::Dark).isValid(),
                     qPrintable(QString("dark token %1 invalid").arg(i)));
        }
    }
};

QTEST_APPLESS_MAIN(ThemeTokensTest)
#include "ThemeTokensTest.moc"
```

- [ ] **Step 2: Create the header + a stub impl**

Create `core/include/janus/core/ThemeTokens.h`:

```cpp
#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QColor>

namespace janus::core {

// Resolve a design token to its sRGB color for the given mode.
JANUS_CORE_API QColor tokenColor(janus::plugin::ThemeToken token,
                                 janus::plugin::ThemeMode mode);

}  // namespace janus::core
```

Create `core/src/ThemeTokens.cpp` with a stub:

```cpp
#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

namespace janus::core {

QColor tokenColor(janus::plugin::ThemeToken, janus::plugin::ThemeMode) {
    return QColor();   // stub
}

}  // namespace janus::core
```

- [ ] **Step 3: Wire into CMake**

In `core/CMakeLists.txt`, add to `_public_headers`:

```cmake
    include/janus/core/ThemeTokens.h
```

and to `_sources`:

```cmake
    src/ThemeTokens.cpp
```

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · 设计 token 表（oklch 字面量 → sRGB）。
add_executable(tThemeTokens ThemeTokensTest.cpp)
target_link_libraries(tThemeTokens PRIVATE janus::janus-core janus::janus-base Qt6::Gui Qt6::Test)
add_test(NAME ThemeTokens COMMAND tThemeTokens)
set_tests_properties(ThemeTokens PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 4: Build and run to verify it FAILS**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeTokens
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeTokens --output-on-failure
```
Expected: FAIL (stub returns invalid colors).

- [ ] **Step 5: Implement the table**

Replace the whole body of `core/src/ThemeTokens.cpp`:

```cpp
#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <array>

namespace janus::core {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

struct Oklch { double l, c, h, a; };

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// Light theme — tokens.css :root / [data-theme="light"].
constexpr std::array<Oklch, kCount> kLight = {{
    /* Stage           */ {0.925, 0.004, 240, 1.0},
    /* StageEdge        */ {0.90,  0.004, 240, 1.0},
    /* Surface          */ {0.992, 0.002, 240, 1.0},
    /* SurfaceRaised    */ {1.0,   0.0,   0,   1.0},
    /* SurfaceSunken    */ {0.965, 0.003, 240, 1.0},
    /* SurfaceHover     */ {0.955, 0.004, 240, 1.0},
    /* SurfaceActive    */ {0.93,  0.006, 240, 1.0},
    /* Hairline         */ {0.90,  0.004, 240, 1.0},
    /* HairlineStrong   */ {0.84,  0.005, 240, 1.0},
    /* Text             */ {0.28,  0.012, 250, 1.0},
    /* TextMuted        */ {0.50,  0.010, 250, 1.0},
    /* TextFaint        */ {0.64,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.005, 220, 1.0},
    /* AccentCyan       */ {0.62,  0.115, 222, 1.0},
    /* AccentCyanHover  */ {0.56,  0.120, 222, 1.0},
    /* AccentCyanPress  */ {0.50,  0.120, 222, 1.0},
    /* AccentCyanSoft   */ {0.93,  0.035, 220, 1.0},
    /* AccentCyanLine   */ {0.78,  0.075, 220, 1.0},
    /* AccentMagenta    */ {0.56,  0.175, 352, 1.0},
    /* AccentMagentaHov */ {0.50,  0.180, 352, 1.0},
    /* AccentMagentaPrs */ {0.44,  0.175, 352, 1.0},
    /* AccentMagentaSft */ {0.94,  0.045, 350, 1.0},
    /* AccentMagentaLin */ {0.80,  0.090, 350, 1.0},
    /* Success          */ {0.60,  0.13,  155, 1.0},
    /* Warning          */ {0.70,  0.14,  75,  1.0},
    /* Danger           */ {0.58,  0.18,  25,  1.0},
}};

// Dark theme — tokens.css [data-theme="dark"].
constexpr std::array<Oklch, kCount> kDark = {{
    /* Stage           */ {0.155, 0.006, 250, 1.0},
    /* StageEdge        */ {0.12,  0.006, 250, 1.0},
    /* Surface          */ {0.215, 0.007, 250, 1.0},
    /* SurfaceRaised    */ {0.255, 0.008, 250, 1.0},
    /* SurfaceSunken    */ {0.185, 0.006, 250, 1.0},
    /* SurfaceHover     */ {0.275, 0.009, 250, 1.0},
    /* SurfaceActive    */ {0.315, 0.010, 250, 1.0},
    /* Hairline         */ {0.30,  0.008, 250, 1.0},
    /* HairlineStrong   */ {0.38,  0.010, 250, 1.0},
    /* Text             */ {0.93,  0.004, 250, 1.0},
    /* TextMuted        */ {0.70,  0.008, 250, 1.0},
    /* TextFaint        */ {0.55,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.16,  0.01,  250, 1.0},
    /* AccentCyan       */ {0.74,  0.115, 220, 1.0},
    /* AccentCyanHover  */ {0.80,  0.110, 220, 1.0},
    /* AccentCyanPress  */ {0.68,  0.115, 220, 1.0},
    /* AccentCyanSoft   */ {0.74,  0.115, 220, 0.16},
    /* AccentCyanLine   */ {0.74,  0.115, 220, 0.40},
    /* AccentMagenta    */ {0.70,  0.165, 352, 1.0},
    /* AccentMagentaHov */ {0.76,  0.160, 352, 1.0},
    /* AccentMagentaPrs */ {0.64,  0.165, 352, 1.0},
    /* AccentMagentaSft */ {0.70,  0.165, 352, 0.16},
    /* AccentMagentaLin */ {0.70,  0.165, 352, 0.40},
    /* Success          */ {0.72,  0.13,  155, 1.0},
    /* Warning          */ {0.78,  0.13,  75,  1.0},
    /* Danger           */ {0.68,  0.17,  25,  1.0},
}};
}  // namespace

QColor tokenColor(ThemeToken token, ThemeMode mode) {
    const int i = static_cast<int>(token);
    if (i < 0 || i >= kCount)
        return QColor();
    const Oklch& v = (mode == ThemeMode::Dark) ? kDark[i] : kLight[i];
    return oklchToSrgb(v.l, v.c, v.h, v.a);
}

}  // namespace janus::core
```

- [ ] **Step 6: Build and run to verify it PASSES**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeTokens
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeTokens --output-on-failure
```
Expected: PASS (7 of 7).

- [ ] **Step 7: Commit**

```bash
git add core/include/janus/core/ThemeTokens.h core/src/ThemeTokens.cpp core/CMakeLists.txt tests/ThemeTokensTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): design-token table (light/dark, cyan/magenta)"
```

---

## Task 4: QSS generator + QPalette builder (core)

Produces the baseline app-chrome stylesheet and a matching `QPalette`. The active accent (Viewer→cyan, Editor→magenta) is substituted into the interactive roles. Selection/focus tints are derived from the active accent at fixed alpha (matching `tokens.css` `--selection` 0.18 / `--focus-ring` 0.45).

**Files:**
- Create: `core/include/janus/core/ThemeStyleSheet.h`
- Create: `core/src/ThemeStyleSheet.cpp`
- Create: `tests/ThemeStyleSheetTest.cpp`
- Modify: `core/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/ThemeStyleSheetTest.cpp`:

```cpp
#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include <QtTest/QtTest>

using janus::core::buildPalette;
using janus::core::generateStyleSheet;
using janus::core::tokenColor;
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class ThemeStyleSheetTest : public QObject {
    Q_OBJECT
private slots:
    void styleSheetIsNonEmpty() {
        QVERIFY(!generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer).isEmpty());
    }
    void styleSheetCarriesSurfaceAndAccent() {
        const QString qss = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        QVERIFY(qss.contains(tokenColor(ThemeToken::Surface, ThemeMode::Light).name()));
        QVERIFY(qss.contains(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light).name()));
    }
    void viewerUsesCyanEditorUsesMagenta() {
        const QString viewer = generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer);
        const QString editor = generateStyleSheet(ThemeMode::Light, ThemeAccent::Editor);
        QVERIFY(viewer.contains(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light).name()));
        QVERIFY(editor.contains(tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light).name()));
        QVERIFY(viewer != editor);
    }
    void lightAndDarkDiffer() {
        QVERIFY(generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer)
                != generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer));
    }
    void paletteWindowMatchesSurface() {
        const QPalette p = buildPalette(ThemeMode::Light, ThemeAccent::Viewer);
        QCOMPARE(p.color(QPalette::Window), tokenColor(ThemeToken::Surface, ThemeMode::Light));
    }
    void paletteHighlightFollowsAccent() {
        const QPalette viewer = buildPalette(ThemeMode::Light, ThemeAccent::Viewer);
        const QPalette editor = buildPalette(ThemeMode::Light, ThemeAccent::Editor);
        QCOMPARE(viewer.color(QPalette::Highlight),
                 tokenColor(ThemeToken::AccentCyan, ThemeMode::Light));
        QCOMPARE(editor.color(QPalette::Highlight),
                 tokenColor(ThemeToken::AccentMagenta, ThemeMode::Light));
    }
    void darkSoftAccentRendersAsRgba() {
        // Dark AccentCyanSoft has alpha 0.16 -> %accent-soft% must render via the
        // css() semi-transparent branch as rgba(...), not #rrggbb.
        const QString qss = generateStyleSheet(ThemeMode::Dark, ThemeAccent::Viewer);
        const QColor soft = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QVERIFY(soft.alpha() < 255);
        const QString expected = QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(soft.red()).arg(soft.green()).arg(soft.blue())
            .arg(QString::number(soft.alphaF(), 'f', 3));
        QVERIFY2(qss.contains(expected), qPrintable(expected));
    }
};

QTEST_MAIN(ThemeStyleSheetTest)
#include "ThemeStyleSheetTest.moc"
```

- [ ] **Step 2: Create the header + stub impl**

Create `core/include/janus/core/ThemeStyleSheet.h`:

```cpp
#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QPalette>
#include <QString>

namespace janus::core {

// Generate the baseline app-chrome QSS for the given mode + active accent.
JANUS_CORE_API QString generateStyleSheet(janus::plugin::ThemeMode mode,
                                          janus::plugin::ThemeAccent accent);

// Build a QPalette aligned with the token table for the given mode + accent.
JANUS_CORE_API QPalette buildPalette(janus::plugin::ThemeMode mode,
                                     janus::plugin::ThemeAccent accent);

}  // namespace janus::core
```

Create `core/src/ThemeStyleSheet.cpp` with stubs:

```cpp
#include "janus/core/ThemeStyleSheet.h"

namespace janus::core {

QString generateStyleSheet(janus::plugin::ThemeMode, janus::plugin::ThemeAccent) {
    return QString();   // stub
}
QPalette buildPalette(janus::plugin::ThemeMode, janus::plugin::ThemeAccent) {
    return QPalette();  // stub
}

}  // namespace janus::core
```

- [ ] **Step 3: Wire into CMake**

In `core/CMakeLists.txt`, add to `_public_headers`:

```cmake
    include/janus/core/ThemeStyleSheet.h
```

and to `_sources`:

```cmake
    src/ThemeStyleSheet.cpp
```

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · QSS 生成 + QPalette 构建（构造 QApplication，故 offscreen）。
add_executable(tThemeStyleSheet ThemeStyleSheetTest.cpp)
target_link_libraries(tThemeStyleSheet PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME ThemeStyleSheet COMMAND tThemeStyleSheet)
set_tests_properties(ThemeStyleSheet PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 4: Build and run to verify it FAILS**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeStyleSheet
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeStyleSheet --output-on-failure
```
Expected: FAIL (`styleSheetIsNonEmpty` fails — stub returns empty).

- [ ] **Step 5: Implement the generator + palette**

Replace the whole body of `core/src/ThemeStyleSheet.cpp`:

```cpp
#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include <QHash>

namespace janus::core {

namespace {
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

QString css(const QColor& c) {
    if (c.alpha() == 255)
        return c.name(QColor::HexRgb);   // "#rrggbb"
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(QString::number(c.alphaF(), 'f', 3));
}

// Active-accent token families: Viewer -> cyan, Editor -> magenta.
struct AccentSet {
    ThemeToken base, hover, press, soft, line;
};
AccentSet accentTokens(ThemeAccent a) {
    if (a == ThemeAccent::Editor)
        return {ThemeToken::AccentMagenta, ThemeToken::AccentMagentaHover,
                ThemeToken::AccentMagentaPress, ThemeToken::AccentMagentaSoft,
                ThemeToken::AccentMagentaLine};
    return {ThemeToken::AccentCyan, ThemeToken::AccentCyanHover,
            ThemeToken::AccentCyanPress, ThemeToken::AccentCyanSoft,
            ThemeToken::AccentCyanLine};
}

}  // namespace

QString generateStyleSheet(ThemeMode mode, ThemeAccent accent) {
    const AccentSet acc = accentTokens(accent);
    const QColor accentBase = tokenColor(acc.base, mode);

    QHash<QString, QString> v;
    v["surface"]        = css(tokenColor(ThemeToken::Surface, mode));
    v["surface-raised"] = css(tokenColor(ThemeToken::SurfaceRaised, mode));
    v["surface-sunken"] = css(tokenColor(ThemeToken::SurfaceSunken, mode));
    v["surface-hover"]  = css(tokenColor(ThemeToken::SurfaceHover, mode));
    v["surface-active"] = css(tokenColor(ThemeToken::SurfaceActive, mode));
    v["hairline"]       = css(tokenColor(ThemeToken::Hairline, mode));
    v["hairline-strong"]= css(tokenColor(ThemeToken::HairlineStrong, mode));
    v["text"]           = css(tokenColor(ThemeToken::Text, mode));
    v["text-muted"]     = css(tokenColor(ThemeToken::TextMuted, mode));
    v["text-faint"]     = css(tokenColor(ThemeToken::TextFaint, mode));
    v["text-on-accent"] = css(tokenColor(ThemeToken::TextOnAccent, mode));
    v["accent"]         = css(accentBase);
    v["accent-hover"]   = css(tokenColor(acc.hover, mode));
    v["accent-press"]   = css(tokenColor(acc.press, mode));
    v["accent-soft"]    = css(tokenColor(acc.soft, mode));
    v["accent-line"]    = css(tokenColor(acc.line, mode));

    // Baseline app-chrome stylesheet. %marker% tokens are replaced below.
    // NOTE: item/line-edit selection uses solid %accent% for legibility; the
    // 18%-alpha --selection tint and --danger styling arrive with later plans
    // (selection overlays / dialogs with destructive actions).
    QString qss = QStringLiteral(R"(
QWidget {
    background-color: %surface%;
    color: %text%;
    font-family: "Space Grotesk", "Noto Sans SC", "Segoe UI", system-ui, sans-serif;
    font-size: 13px;
}
QMainWindow, QDialog { background-color: %surface%; }
QToolTip {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    padding: 4px 8px;
}
QMenuBar { background-color: %surface%; border-bottom: 1px solid %hairline%; }
QMenuBar::item { background: transparent; padding: 4px 10px; }
QMenuBar::item:selected { background-color: %accent-soft%; color: %text%; }
QMenuBar::item:pressed { background-color: %accent%; color: %text-on-accent%; }
QMenu { background-color: %surface-raised%; border: 1px solid %hairline-strong%; padding: 4px; }
QMenu::item { padding: 5px 24px 5px 12px; border-radius: 6px; }
QMenu::item:selected { background-color: %accent%; color: %text-on-accent%; }
QMenu::separator { height: 1px; background: %hairline%; margin: 4px 8px; }
QStatusBar { background-color: %surface-sunken%; color: %text-muted%; border-top: 1px solid %hairline%; }
QStatusBar::item { border: none; }
QPushButton {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 5px 14px;
}
QPushButton:hover { background-color: %surface-hover%; border-color: %accent-line%; }
QPushButton:pressed { background-color: %surface-active%; }
QPushButton:default { background-color: %accent%; color: %text-on-accent%; border-color: %accent%; }
QPushButton:default:hover { background-color: %accent-hover%; }
QPushButton:default:pressed { background-color: %accent-press%; }
QPushButton:disabled { color: %text-faint%; border-color: %hairline%; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QTextEdit {
    background-color: %surface-raised%;
    color: %text%;
    border: 1px solid %hairline-strong%;
    border-radius: 6px;
    padding: 4px 8px;
    selection-background-color: %accent%;
    selection-color: %text-on-accent%;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border: 1px solid %accent%; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox QAbstractItemView {
    background-color: %surface-raised%;
    border: 1px solid %hairline-strong%;
    selection-background-color: %accent%;
    selection-color: %text-on-accent%;
}
QListView, QTreeView, QTableView {
    background-color: %surface%;
    border: 1px solid %hairline%;
    outline: none;
}
QListView::item:hover, QTreeView::item:hover { background-color: %surface-hover%; }
QListView::item:selected, QTreeView::item:selected {
    background-color: %accent%;
    color: %text-on-accent%;
}
QDockWidget { titlebar-close-icon: none; }
QDockWidget::title {
    background-color: %surface-sunken%;
    padding: 5px 8px;
    border-bottom: 1px solid %hairline%;
}
QScrollBar:vertical { background: transparent; width: 12px; margin: 0; }
QScrollBar::handle:vertical { background: %hairline-strong%; border-radius: 5px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: %accent-line%; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 0; }
QScrollBar::handle:horizontal { background: %hairline-strong%; border-radius: 5px; min-width: 28px; }
QScrollBar::handle:horizontal:hover { background: %accent-line%; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QCheckBox, QRadioButton { spacing: 6px; }
QTabBar::tab {
    background: %surface-sunken%;
    color: %text-muted%;
    padding: 6px 14px;
    border: 1px solid %hairline%;
    border-bottom: none;
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
}
QTabBar::tab:selected { background: %surface-raised%; color: %text%; }
QTabWidget::pane { border: 1px solid %hairline%; top: -1px; }
)");

    for (auto it = v.cbegin(); it != v.cend(); ++it)
        qss.replace(QStringLiteral("%") + it.key() + QStringLiteral("%"), it.value());
    return qss;
}

QPalette buildPalette(ThemeMode mode, ThemeAccent accent) {
    const AccentSet acc = accentTokens(accent);
    const QColor accentBase = tokenColor(acc.base, mode);
    QPalette p;
    p.setColor(QPalette::Window,          tokenColor(ThemeToken::Surface, mode));
    p.setColor(QPalette::WindowText,      tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::Base,            tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::AlternateBase,   tokenColor(ThemeToken::SurfaceSunken, mode));
    p.setColor(QPalette::Text,            tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::Button,          tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::ButtonText,      tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::ToolTipBase,     tokenColor(ThemeToken::SurfaceRaised, mode));
    p.setColor(QPalette::ToolTipText,     tokenColor(ThemeToken::Text, mode));
    p.setColor(QPalette::PlaceholderText, tokenColor(ThemeToken::TextFaint, mode));
    p.setColor(QPalette::Highlight,       accentBase);
    p.setColor(QPalette::HighlightedText, tokenColor(ThemeToken::TextOnAccent, mode));
    p.setColor(QPalette::Link,            accentBase);
    p.setColor(QPalette::LinkVisited,     tokenColor(acc.press, mode));

    const QColor faint = tokenColor(ThemeToken::TextFaint, mode);
    p.setColor(QPalette::Disabled, QPalette::WindowText, faint);
    p.setColor(QPalette::Disabled, QPalette::Text, faint);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, faint);
    return p;
}

}  // namespace janus::core
```

- [ ] **Step 6: Build and run to verify it PASSES**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeStyleSheet
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeStyleSheet --output-on-failure
```
Expected: PASS (6 of 6).

- [ ] **Step 7: Commit**

```bash
git add core/include/janus/core/ThemeStyleSheet.h core/src/ThemeStyleSheet.cpp core/CMakeLists.txt tests/ThemeStyleSheetTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): baseline QSS generator + QPalette builder"
```

---

## Task 5: Concrete ThemeService (ui)

Implements `IThemeService`: reads/writes persisted mode+accent, applies QSS+palette to `qApp`, and publishes `theme.changed`. Exported (`JANUS_UI_API`) so `main.cpp` constructs it and the integration test links it.

**Files:**
- Create: `ui/include/janus/ui/ThemeService.h`
- Create: `ui/src/ThemeService.cpp`
- Create: `tests/ThemeServiceTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/ThemeServiceTest.cpp`:

```cpp
#include "janus/ui/ThemeService.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QHash>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

// In-memory IConfigStore so the test never touches the registry.
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return m.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

class ThemeServiceTest : public QObject {
    Q_OBJECT
private slots:
    void defaultsToLightViewer() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        QCOMPARE(svc.mode(), ThemeMode::Light);
        QCOMPARE(svc.accent(), ThemeAccent::Viewer);
    }
    void applyPopulatesAppStyleSheet() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        QVERIFY(!qApp->styleSheet().isEmpty());
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Light).name()));
    }
    void setModePersistsAppliesAndPublishes() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        int events = 0; QVariantMap last;
        bus.subscribe(janus::plugin::kThemeChangedTopic,
                      [&](const QVariantMap& p) { ++events; last = p; });
        svc.setMode(ThemeMode::Dark);
        QCOMPARE(svc.mode(), ThemeMode::Dark);
        QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
        QCOMPARE(events, 1);
        QCOMPARE(last.value("mode").toInt(), 1);
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
    }
    void constructorReadsPersistedValues() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        cfg.set("theme/mode", 1);     // Dark
        cfg.set("theme/accent", 1);   // Editor
        janus::ui::ThemeService svc(&cfg, &bus);
        QCOMPARE(svc.mode(), ThemeMode::Dark);
        QCOMPARE(svc.accent(), ThemeAccent::Editor);
    }
    void colorResolvesForCurrentMode() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.setMode(ThemeMode::Dark);
        QCOMPARE(svc.color(ThemeToken::Surface),
                 janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void redundantSetDoesNotPublish() {
        // No-op guard: setting the already-current mode/accent must not restyle
        // or fire a spurious theme.changed event.
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);   // defaults Light/Viewer
        int events = 0;
        bus.subscribe(janus::plugin::kThemeChangedTopic,
                      [&](const QVariantMap&) { ++events; });
        svc.setMode(ThemeMode::Light);
        svc.setAccent(ThemeAccent::Viewer);
        QCOMPARE(events, 0);
    }
};

QTEST_MAIN(ThemeServiceTest)
#include "ThemeServiceTest.moc"
```

- [ ] **Step 2: Create the header + stub impl**

Create `ui/include/janus/ui/ThemeService.h`:

```cpp
#pragma once

#include "janus/ui/janus_ui_export.h"

#include "janus/plugin/IThemeService.h"

namespace janus::base   { class IConfigStore; class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::ui {

// Concrete theme controller. Owns no Qt parent; lives for the app lifetime
// (constructed in main.cpp). apply() touches qApp, so a QApplication must exist.
class JANUS_UI_API ThemeService final : public janus::plugin::IThemeService {
public:
    ThemeService(janus::base::IConfigStore* config,
                 janus::plugin::IEventBus* bus,
                 janus::base::ILogger* logger = nullptr);
    ~ThemeService() override;

    janus::plugin::ThemeMode   mode()   const override;
    janus::plugin::ThemeAccent accent() const override;
    void setMode(janus::plugin::ThemeMode mode) override;
    void setAccent(janus::plugin::ThemeAccent accent) override;
    QColor color(janus::plugin::ThemeToken token) const override;

    // Apply the current mode+accent to qApp (stylesheet + palette).
    void apply();

    // Load bundled design fonts from the :/janus/fonts resource (Task 8).
    // Returns the families successfully registered. Safe no-op if absent.
    QStringList loadBundledFonts();

private:
    void persist();
    void broadcast();

    janus::base::IConfigStore* m_config = nullptr;
    janus::plugin::IEventBus*  m_bus    = nullptr;
    janus::base::ILogger*      m_logger = nullptr;
    janus::plugin::ThemeMode   m_mode;
    janus::plugin::ThemeAccent m_accent;
};

}  // namespace janus::ui
```

Create `ui/src/ThemeService.cpp` with stubs:

```cpp
#include "janus/ui/ThemeService.h"

namespace janus::ui {

ThemeService::ThemeService(janus::base::IConfigStore* config,
                           janus::plugin::IEventBus* bus,
                           janus::base::ILogger* logger)
    : m_config(config), m_bus(bus), m_logger(logger),
      m_mode(janus::plugin::ThemeMode::Light),
      m_accent(janus::plugin::ThemeAccent::Viewer) {}

ThemeService::~ThemeService() = default;

janus::plugin::ThemeMode   ThemeService::mode() const   { return m_mode; }
janus::plugin::ThemeAccent ThemeService::accent() const { return m_accent; }
void ThemeService::setMode(janus::plugin::ThemeMode) {}
void ThemeService::setAccent(janus::plugin::ThemeAccent) {}
QColor ThemeService::color(janus::plugin::ThemeToken) const { return QColor(); }
void ThemeService::apply() {}
QStringList ThemeService::loadBundledFonts() { return {}; }
void ThemeService::persist() {}
void ThemeService::broadcast() {}

}  // namespace janus::ui
```

- [ ] **Step 3: Wire into CMake**

In `ui/CMakeLists.txt`, add to `_public_headers`:

```cmake
    include/janus/ui/ThemeService.h
```

and to `_sources` (after `src/MainWindow.cpp`):

```cmake
    src/ThemeService.cpp
```

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · ThemeService 集成（链接 janus-ui，offscreen QApplication）。
add_executable(tThemeService ThemeServiceTest.cpp)
target_link_libraries(tThemeService PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeService COMMAND tThemeService)
set_tests_properties(ThemeService PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 4: Build and run to verify it FAILS**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeService
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThemeService$" --output-on-failure
```
Expected: FAIL (`applyPopulatesAppStyleSheet` — stub leaves stylesheet empty).

- [ ] **Step 5: Implement ThemeService**

Replace the whole body of `ui/src/ThemeService.cpp`:

```cpp
#include "janus/ui/ThemeService.h"

#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QFontDatabase>
#include <QVariantMap>

namespace janus::ui {

namespace {
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;

ThemeMode modeFromInt(int v) { return v == 1 ? ThemeMode::Dark : ThemeMode::Light; }
ThemeAccent accentFromInt(int v) { return v == 1 ? ThemeAccent::Editor : ThemeAccent::Viewer; }
}  // namespace

ThemeService::ThemeService(janus::base::IConfigStore* config,
                           janus::plugin::IEventBus* bus,
                           janus::base::ILogger* logger)
    : m_config(config), m_bus(bus), m_logger(logger),
      m_mode(ThemeMode::Light), m_accent(ThemeAccent::Viewer) {
    if (m_config) {
        m_mode = modeFromInt(m_config->get(QStringLiteral("theme/mode"), 0).toInt());
        m_accent = accentFromInt(m_config->get(QStringLiteral("theme/accent"), 0).toInt());
    }
}

ThemeService::~ThemeService() = default;

ThemeMode   ThemeService::mode() const   { return m_mode; }
ThemeAccent ThemeService::accent() const { return m_accent; }

void ThemeService::setMode(ThemeMode mode) {
    if (mode == m_mode) return;
    m_mode = mode;
    apply();
    persist();
    broadcast();
}

void ThemeService::setAccent(ThemeAccent accent) {
    if (accent == m_accent) return;
    m_accent = accent;
    apply();
    persist();
    broadcast();
}

QColor ThemeService::color(janus::plugin::ThemeToken token) const {
    return janus::core::tokenColor(token, m_mode);
}

void ThemeService::apply() {
    if (auto* app = qApp) {
        app->setPalette(janus::core::buildPalette(m_mode, m_accent));
        app->setStyleSheet(janus::core::generateStyleSheet(m_mode, m_accent));
    }
}

QStringList ThemeService::loadBundledFonts() {
    static const char* kFiles[] = {
        ":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf",
        ":/janus/fonts/NotoSansSC-VariableFont_wght.ttf",
        ":/janus/fonts/JetBrainsMono-Regular.ttf",
        ":/janus/fonts/JetBrainsMono-Medium.ttf",
    };
    QStringList families;
    for (const char* path : kFiles) {
        QFile f(QString::fromLatin1(path));
        if (!f.open(QIODevice::ReadOnly)) {
            if (m_logger)
                m_logger->warn("janus.theme",
                    QStringLiteral("font resource missing: %1").arg(path));
            continue;
        }
        const int id = QFontDatabase::addApplicationFontFromData(f.readAll());
        if (id < 0) {
            if (m_logger)
                m_logger->warn("janus.theme",
                    QStringLiteral("font failed to register: %1").arg(path));
            continue;
        }
        families += QFontDatabase::applicationFontFamilies(id);
    }
    if (m_logger)
        m_logger->info("janus.theme",
            QStringLiteral("loaded %1 font family(ies): %2")
                .arg(families.size()).arg(families.join(QStringLiteral(", "))));
    return families;
}

void ThemeService::persist() {
    if (!m_config) return;
    m_config->set(QStringLiteral("theme/mode"), static_cast<int>(m_mode));
    m_config->set(QStringLiteral("theme/accent"), static_cast<int>(m_accent));
    m_config->sync();
}

void ThemeService::broadcast() {
    if (!m_bus) return;
    QVariantMap p;
    p.insert(QStringLiteral("mode"), static_cast<int>(m_mode));
    p.insert(QStringLiteral("accent"), static_cast<int>(m_accent));
    m_bus->publish(QString::fromLatin1(janus::plugin::kThemeChangedTopic), p);
}

}  // namespace janus::ui
```

- [ ] **Step 6: Build and run to verify it PASSES**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeService
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThemeService$" --output-on-failure
```
Expected: PASS (5 of 5).

- [ ] **Step 7: Commit**

```bash
git add ui/include/janus/ui/ThemeService.h ui/src/ThemeService.cpp ui/CMakeLists.txt tests/ThemeServiceTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): ThemeService (persist + apply to qApp + bus broadcast)"
```

---

## Task 6: Wire ThemeService into the app (main.cpp)

Construct the service before the window, register it for plugins, apply the theme before `show()`.

**Files:**
- Modify: `app/src/main.cpp`

- [ ] **Step 1: Add the include**

In `app/src/main.cpp`, after `#include "janus/ui/MainWindow.h"` (line 11) add:

```cpp
#include "janus/ui/ThemeService.h"
```

- [ ] **Step 2: Construct, register, and apply the service**

In `app/src/main.cpp`, replace this block:

```cpp
    janus::plugin::PluginManager pluginMgr(&ctx, &config);
    janus::ui::MainWindow window(&ctx, &pluginMgr);
```

with:

```cpp
    janus::ui::ThemeService theme(&config, ctx.eventBus(), &logger);
    ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
    theme.loadBundledFonts();
    theme.apply();

    janus::plugin::PluginManager pluginMgr(&ctx, &config);
    janus::ui::MainWindow window(&ctx, &pluginMgr);
```

Add the matching includes near the other plugin includes (after `#include "janus/plugin/PluginManager.h"`):

```cpp
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"   // ICoreContext only forward-declares IServiceLocator; registerService<> template needs the full definition
```

- [ ] **Step 3: Build the app**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target JanusPic
```
Expected: builds clean (no new warnings from this change).

- [ ] **Step 4: Smoke-run and observe the theme**

Run the app and confirm the window chrome is themed (light surfaces, cyan accents on menu selection/buttons):
```
D:/Code/JanusPic/build/vs-x64-opencv/bin/Release/JanusPic.exe
```
Expected: menus/status bar/buttons render with the design palette (not the default Windows style). Close the window.

- [ ] **Step 5: Commit**

```bash
git add app/src/main.cpp
git commit -m "feat(theme): construct, register, and apply ThemeService at startup"
```

---

## Task 7: Appearance menu — runtime theme toggle (MainWindow)

Adds a Settings ▸ 外观 submenu with checkable Light/Dark and Viewer/Editor actions driving the registered `IThemeService`.

**Files:**
- Modify: `ui/src/MainWindow.cpp`
- Create: `tests/ThemeToggleE2ETest.cpp`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Locate the Settings menu construction**

Run:
```
grep -n "m_settingsMenu" D:/Code/JanusPic/ui/src/MainWindow.cpp
```
Expected: a line in `buildMenus()` where `m_settingsMenu` is created/populated (e.g. `m_settingsMenu = menuBar()->addMenu(...)`). Note the line number; the new code goes after the existing settings actions are added to `m_settingsMenu`.

- [ ] **Step 2: Add the required includes**

At the top of `ui/src/MainWindow.cpp`, ensure these includes are present (add any that are missing):

```cpp
#include "janus/plugin/IThemeService.h"
#include <QActionGroup>
#include <QMenu>
```

- [ ] **Step 3: Build the Appearance submenu**

In `MainWindow::buildMenus()`, immediately after the block that populates `m_settingsMenu`, insert:

```cpp
    // 外观（主题）：浅/深 + 看图态(青)/编辑态(品红)。驱动已注册的 IThemeService。
    // m_ctx 可能为 null（与本文件其余 m_ctx 用法一致地做空保护）。
    auto* locator = (m_ctx ? m_ctx->services() : nullptr);
    if (auto* theme = locator ? locator->get<janus::plugin::IThemeService>() : nullptr) {
        QMenu* appearance = m_settingsMenu->addMenu(tr("外观"));

        auto* modeGroup = new QActionGroup(this);
        modeGroup->setExclusive(true);
        QAction* lightAct = appearance->addAction(tr("浅色"));
        QAction* darkAct  = appearance->addAction(tr("深色"));
        for (QAction* a : {lightAct, darkAct}) { a->setCheckable(true); modeGroup->addAction(a); }
        lightAct->setChecked(theme->mode() == janus::plugin::ThemeMode::Light);
        darkAct->setChecked(theme->mode() == janus::plugin::ThemeMode::Dark);
        connect(lightAct, &QAction::triggered, this,
                [theme] { theme->setMode(janus::plugin::ThemeMode::Light); });
        connect(darkAct, &QAction::triggered, this,
                [theme] { theme->setMode(janus::plugin::ThemeMode::Dark); });

        appearance->addSeparator();

        auto* accentGroup = new QActionGroup(this);
        accentGroup->setExclusive(true);
        QAction* viewerAct = appearance->addAction(tr("看图态（青）"));
        QAction* editorAct = appearance->addAction(tr("编辑态（品红）"));
        for (QAction* a : {viewerAct, editorAct}) { a->setCheckable(true); accentGroup->addAction(a); }
        viewerAct->setChecked(theme->accent() == janus::plugin::ThemeAccent::Viewer);
        editorAct->setChecked(theme->accent() == janus::plugin::ThemeAccent::Editor);
        connect(viewerAct, &QAction::triggered, this,
                [theme] { theme->setAccent(janus::plugin::ThemeAccent::Viewer); });
        connect(editorAct, &QAction::triggered, this,
                [theme] { theme->setAccent(janus::plugin::ThemeAccent::Editor); });
    }
```

- [ ] **Step 4: Write the E2E test**

Create `tests/ThemeToggleE2ETest.cpp`:

```cpp
#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"
#include "janus/core/CoreContext.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QAction>
#include <QHash>

using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

static QAction* findActionByText(QObject* root, const QString& text) {
    const auto actions = root->findChildren<QAction*>();
    for (QAction* a : actions)
        if (a->text() == text) return a;
    return nullptr;
}

class ThemeToggleE2ETest : public QObject {
    Q_OBJECT
private slots:
    void darkActionSwitchesAppStyleSheet() {
        FakeConfig cfg;
        janus::base::ILogger& logger = janus::base::Logger::instance();
        janus::core::CoreContext ctx(&logger, &cfg);
        janus::ui::ThemeService theme(&cfg, ctx.eventBus(), &logger);
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        theme.apply();

        janus::ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        QAction* dark = findActionByText(&window, QStringLiteral("深色"));
        QVERIFY2(dark, "未找到 外观>深色 菜单项");
        dark->trigger();

        QCOMPARE(theme.mode(), ThemeMode::Dark);
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
        QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
    }
};

QTEST_MAIN(ThemeToggleE2ETest)
#include "ThemeToggleE2ETest.moc"
```

- [ ] **Step 5: Register the E2E test**

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · 外观菜单端到端（真实 MainWindow 切深色）。
add_executable(tThemeToggleE2E ThemeToggleE2ETest.cpp)
target_link_libraries(tThemeToggleE2E PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeToggleE2E COMMAND tThemeToggleE2E)
set_tests_properties(ThemeToggleE2E PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 6: Build and run to verify it PASSES**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeToggleE2E
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeToggleE2E --output-on-failure
```
Expected: PASS (1 of 1). If the action isn't found, re-check Step 3's insertion point is inside `buildMenus()` and `m_settingsMenu` is non-null there.

- [ ] **Step 7: Commit**

```bash
git add ui/src/MainWindow.cpp tests/ThemeToggleE2ETest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): Settings>外观 runtime light/dark + viewer/editor toggle"
```

---

## Task 8: Bundle the design fonts (Qt resources)

Adds the three OFL design fonts as compiled-in Qt resources and loads them at startup. This is the project's **first** `.qrc`; `CMAKE_AUTORCC` (root `CMakeLists.txt:19`) compiles any `.qrc` listed in a target's sources.

> **Why a separate task:** `rcc` fails the build if a `.qrc` references a missing file, so the `.qrc` is created in the SAME step the binaries are placed. Tasks 1–7 stay green with no font binaries; the QSS `font-family` already degrades to "Segoe UI"/system if a family is absent.

**Files:**
- Create: `ui/resources/fonts/SpaceGrotesk-VariableFont_wght.ttf` (download)
- Create: `ui/resources/fonts/NotoSansSC-VariableFont_wght.ttf` (download)
- Create: `ui/resources/fonts/JetBrainsMono-Regular.ttf` (download)
- Create: `ui/resources/fonts/JetBrainsMono-Medium.ttf` (download)
- Create: `ui/resources/janus_theme.qrc`
- Create: `tests/ThemeFontsTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: Acquire the OFL font files**

Download and place these exact files (all SIL Open Font License 1.1):

| File | Source |
|---|---|
| `SpaceGrotesk-VariableFont_wght.ttf` | https://fonts.google.com/specimen/Space+Grotesk → "Get font" → "Download all" → extract the variable TTF |
| `NotoSansSC-VariableFont_wght.ttf` | https://fonts.google.com/noto/specimen/Noto+Sans+SC → "Get font" → "Download all" → extract the variable TTF |
| `JetBrainsMono-Regular.ttf` | https://github.com/JetBrains/JetBrainsMono/releases (latest) → `fonts/ttf/JetBrainsMono-Regular.ttf` |
| `JetBrainsMono-Medium.ttf` | same release → `fonts/ttf/JetBrainsMono-Medium.ttf` |

Place all four under `D:/Code/JanusPic/ui/resources/fonts/`. Then verify (Bash tool):
```
ls -l D:/Code/JanusPic/ui/resources/fonts/
```
Expected: all four `.ttf` files present and non-zero size. (Note: `NotoSansSC-VariableFont_wght.ttf` is large, ~10 MB; this inflates the `janus-ui` DLL and slows the first `rcc` pass — expected and acceptable per the bundle-all-fonts decision.)

- [ ] **Step 2: Create the resource file**

Create `ui/resources/janus_theme.qrc`:

```xml
<!DOCTYPE RCC>
<RCC version="1.0">
  <qresource prefix="/janus/fonts">
    <file alias="SpaceGrotesk-VariableFont_wght.ttf">fonts/SpaceGrotesk-VariableFont_wght.ttf</file>
    <file alias="NotoSansSC-VariableFont_wght.ttf">fonts/NotoSansSC-VariableFont_wght.ttf</file>
    <file alias="JetBrainsMono-Regular.ttf">fonts/JetBrainsMono-Regular.ttf</file>
    <file alias="JetBrainsMono-Medium.ttf">fonts/JetBrainsMono-Medium.ttf</file>
  </qresource>
</RCC>
```

- [ ] **Step 3: Add the .qrc to the janus-ui target**

In `ui/CMakeLists.txt`, add to the `_sources` list:

```cmake
    resources/janus_theme.qrc
```

(`AUTORCC` compiles it into `janus-ui`; the resources are then reachable from any module linking `janus-ui`, including test exes.)

- [ ] **Step 4: Write the failing test**

Create `tests/ThemeFontsTest.cpp`:

```cpp
#include "janus/ui/ThemeService.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QFile>
#include <QHash>

class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

class ThemeFontsTest : public QObject {
    Q_OBJECT
private slots:
    void resourcesArePresent() {
        // All four bundled font resources must be present (a missing entry would
        // silently fail to load at runtime).
        for (const char* p : {
                 ":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf",
                 ":/janus/fonts/NotoSansSC-VariableFont_wght.ttf",
                 ":/janus/fonts/JetBrainsMono-Regular.ttf",
                 ":/janus/fonts/JetBrainsMono-Medium.ttf"}) {
            QVERIFY2(QFile::exists(QString::fromLatin1(p)),
                     qPrintable(QStringLiteral("字体资源缺失: ") + QString::fromLatin1(p)));
        }
    }
    void loadRegistersDesignFamilies() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        const QStringList fams = svc.loadBundledFonts();
        // Assert the Latin UI + mono families by their stable names. Noto Sans SC
        // is intentionally NOT asserted here: the CJK family name Qt reports can
        // vary by platform/locale; resourcesArePresent already guards its bytes.
        QVERIFY2(fams.contains(QStringLiteral("Space Grotesk")),
                 qPrintable(QStringLiteral("loaded: ") + fams.join(',')));
        QVERIFY(fams.contains(QStringLiteral("JetBrains Mono")));
    }
};

QTEST_MAIN(ThemeFontsTest)
#include "ThemeFontsTest.moc"
```

- [ ] **Step 5: Register the test**

In `tests/CMakeLists.txt`, append:

```cmake
# UI 主题地基 · 内嵌设计字体资源加载（addApplicationFontFromData 在 offscreen 可用）。
add_executable(tThemeFonts ThemeFontsTest.cpp)
target_link_libraries(tThemeFonts PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base janus::janus-plugin-sdk
    Qt6::Widgets Qt6::Test)
add_test(NAME ThemeFonts COMMAND tThemeFonts)
set_tests_properties(ThemeFonts PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 6: Build and run to verify it PASSES**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeFonts
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R ThemeFonts --output-on-failure
```
Expected: PASS (2 of 2). (`loadBundledFonts()` is already implemented from Task 5; this task supplies the binaries + `.qrc` it reads. Family names come from the font metadata: "Space Grotesk", "Noto Sans SC", "JetBrains Mono".)

- [ ] **Step 7: Commit**

```bash
git add ui/resources/ ui/CMakeLists.txt tests/ThemeFontsTest.cpp tests/CMakeLists.txt
git commit -m "feat(theme): bundle Space Grotesk / Noto Sans SC / JetBrains Mono (OFL)"
```

---

## Task 9: Full-suite regression + foundation gate

Confirm nothing regressed and the foundation is green end-to-end.

**Files:** none (verification only).

- [ ] **Step 1: Build everything**

```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
```
Expected: full build succeeds. (A benign `'pwsh.exe' is not recognized` line from a post-build copy step is non-fatal.)

- [ ] **Step 2: Run the full test suite**

```
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
Expected: all tests pass, including the seven new ones — `OklchColor`, `ThemeTypes`, `ThemeTokens`, `ThemeStyleSheet`, `ThemeService`, `ThemeToggleE2E`, `ThemeFonts` — and **all pre-existing suites unchanged** (the theme is opt-in via qApp stylesheet; no existing test asserts default-style pixels).

- [ ] **Step 3: Run just the theme suites as a focused gate**

```
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Oklch|ThemeTypes|ThemeTokens|ThemeStyleSheet|ThemeService|ThemeToggleE2E|ThemeFonts" --output-on-failure
```
Expected: 7 passed, 0 failed.

- [ ] **Step 4: Final commit (if any uncommitted verification artifacts)**

```bash
git status
```
Expected: clean tree (all work already committed per-task). If `ctest` produced stray files, do not commit them.

---

## Self-Review (completed by plan author)

**1. Spec coverage** — every foundation requirement maps to a task:
- oklch→sRGB pipeline → Task 1 ✓
- QSS-has-no-variables theme engine (token table + generated QSS + QPalette) → Tasks 3, 4 ✓
- Plugin theme propagation (interface in plugin-sdk + ServiceLocator registration + `theme.changed` bus topic) → Tasks 2, 5, 6 ✓
- v1 pragmatic degradation (blur→solid, no animation/shadow): the baseline QSS uses solid `surface-*` fills and flat borders — no `backdrop-filter`, no box-shadow, no transitions. ✓
- Bundle all three design fonts → Task 8 ✓
- Runtime theme toggle (light/dark + viewer/editor) → Task 7 ✓
- App wiring → Task 6 ✓; regression gate → Task 9 ✓

**2. Placeholder scan** — no "TBD"/"add error handling"/"similar to Task N". Every code step shows complete code; every command shows expected output. Font binaries are the one unavoidable manual fetch (cannot be embedded by a plan) — handled with exact filenames, sources, and a verification step. ✓

**3. Type consistency** — names are consistent across tasks: `oklchToSrgb(L,C,H,alpha)`, `tokenColor(ThemeToken, ThemeMode)`, `generateStyleSheet(ThemeMode, ThemeAccent)`, `buildPalette(ThemeMode, ThemeAccent)`, `ThemeService(IConfigStore*, IEventBus*, ILogger*)` with `mode()/accent()/setMode()/setAccent()/color()/apply()/loadBundledFonts()`. `ThemeToken::Count == 26` matches the 26 enumerators and the two 26-entry tables. `kThemeChangedTopic == "theme.changed"`. Font resource paths in `loadBundledFonts()` (Task 5) exactly match the `.qrc` aliases (Task 8). ✓

---

## Roadmap — subsequent plans (high level)

Plan ① above is the load-bearing foundation. Adopting the full 22-screen design proceeds as independently-shippable plans, each TDD'd and gated like ①:

- **Plan ② — Main viewer surface (Shell A / 青).** Apply tokens to `ImageView` stage/checkerboard, HUD overlay, aerial overlay, color-pick readout, status bar; extend `ThemeToken` with overlay/HUD tokens (`--hud-*`, `--pick-crosshair`, `--stage`, `--checker-*`); first-batch `QIcon` factory (.qrc + high-frequency toolbar/menu icons). Deliverable: the everyday viewer matches the hi-fi viewer screen.
- **Plan ③ — Kernel dialogs + theme reach.** Re-skin the kernel-owned dialogs (`ImagePropertiesDialog`, `MemorySettingsDialog`, `PluginManagerDialog`, `RecentHistoryDialog`) against the shared component kit; optionally add an `ICoreContext::theme()` convenience getter (append-only vtable slot) so consumers skip the ServiceLocator lookup; standardize a `QDialog` base look.
- **Plan ④ — Editor shells + custom-paint kit (Shell B/品红, Shell C/dialog).** Build the workspace (editor) chrome and the reusable custom-painted widgets the design needs that QSS can't express (drop-shadow via `QGraphicsDropShadowEffect`, pill toggles, gradient bands, slider tracks). Wire `ThemeAccent::Editor` (magenta) as the active accent in editor contexts.
- **Plan ⑤ — Per-screen rollout + IA refactor.** Remaining hi-fi screens (command palette, plugin-menu de-bloat / information-architecture refactor, toolbar, settings, batch, etc.), each as a thin slice consuming the now-stable foundation + kit.

Each later plan starts with `superpowers:brainstorming` (if scope is fuzzy) then `superpowers:writing-plans`, and reuses this plan's build/test baseline.
