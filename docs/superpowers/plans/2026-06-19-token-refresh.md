# Token Refresh Implementation Plan (Slice 0)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Refresh the theme-foundation design-token table (`core/src/ThemeTokens.cpp`) to the values of the imported `design_januspic_integration/assets/tokens.css`, so the whole app (and the upcoming browse screen) uses one consistent design system.

**Architecture:** `ThemeToken` enum is unchanged (no ABI churn) — only the two `constexpr std::array<Oklch,26>` data tables (`kLight`/`kDark`) change. Three structural deltas vs. the old values: (1) light `accent-soft`/`accent-line` become alpha-based; (2) the new system has no distinct `accent-press` → `*Press` maps to the new (deeper) `*Hover` value; (3) dark `hairline`/`hairline-strong` become white-with-alpha, and brand/accent hues shift. Three `ThemeTokensTest` assertions that pinned old values are updated; all other theme tests compute their expectations from `tokenColor()` at runtime and adapt automatically.

**Tech Stack:** C++20, Qt 6.10.1, CMake, QtTest. Source of truth: `design_januspic_integration/assets/tokens.css`. Spec: `docs/superpowers/specs/2026-06-19-file-browser-design.md` (切片 0 表 + 复审补遗 F11/menu n/a here).

**Build/test baseline (pre-configured):**
- Build one target: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target <tName>`
- Run one suite: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R <Regex> --output-on-failure`
- Full build/test: drop `--target`/`-R`.
- A benign `'pwsh.exe' is not recognized` line in build output is non-fatal.

---

## File Structure

**Modified:**
- `core/src/ThemeTokens.cpp` — replace the `kLight` and `kDark` array contents (data only; helpers/`tokenColor` unchanged).
- `tests/ThemeTokensTest.cpp` — update 3 slots whose expected values were pinned to the old palette: `accentCyanLightMatchesAccentToken`, `darkSoftTokenCarriesAlpha`, and `lightSoftTokenIsOpaque` (the last renamed, since light soft is now semi-transparent).

**Unchanged but verified green (compute expectations at runtime → auto-adapt):** `tests/ThemeStyleSheetTest.cpp`, `tests/ThemeServiceTest.cpp`, `tests/ThemeToggleE2ETest.cpp`, `tests/OklchColorTest.cpp`, `tests/ThemeTypesTest.cpp`.

---

## Task 1: Refresh token table + adapt pinned tests

TDD: update the pinned test expectations to the NEW values first (they fail against the old table), then swap the table to make them pass.

**Files:**
- Modify: `tests/ThemeTokensTest.cpp`
- Modify: `core/src/ThemeTokens.cpp`

- [ ] **Step 1: Update the three pinned assertions in `tests/ThemeTokensTest.cpp`**

Replace the `accentCyanLightMatchesAccentToken` slot with (new light `--accent` = `oklch(0.575 0.135 232)`):

```cpp
    void accentCyanLightMatchesAccentToken() {
        // AccentCyan is the light interactive accent (tokens.css --accent):
        // oklch(0.575 0.135 232). Guards the table's oklch triple for this slot;
        // oklchToSrgb is independently anchored in OklchColorTest.
        QCOMPARE(tokenColor(ThemeToken::AccentCyan, ThemeMode::Light),
                 janus::core::oklchToSrgb(0.575, 0.135, 232.0));
    }
```

Replace the `darkSoftTokenCarriesAlpha` slot with (new dark `--accent-soft` alpha = 0.18):

```cpp
    void darkSoftTokenCarriesAlpha() {
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Dark);
        QCOMPARE(c.alpha(), 46);   // qRound(0.18 * 255) == 46
    }
```

Replace the `lightSoftTokenIsOpaque` slot entirely with `lightSoftTokenCarriesAlpha` (light soft is now alpha 0.12, no longer opaque):

```cpp
    void lightSoftTokenCarriesAlpha() {
        // New tokens.css makes light --accent-soft alpha-based: oklch(... / 0.12).
        const QColor c = tokenColor(ThemeToken::AccentCyanSoft, ThemeMode::Light);
        QCOMPARE(c.alpha(), 31);   // qRound(0.12 * 255) == 31
    }
```

Leave the other slots (`surfaceRaisedLightIsWhite`, `lightAndDarkSurfacesDiffer`, `cyanAndMagentaDiffer`, `everyTokenResolvesValid`) unchanged — they remain valid under the new values.

- [ ] **Step 2: Build + run to verify the updated tests FAIL against the old table**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeTokens
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThemeTokens$" --output-on-failure
```
Expected: FAIL — `accentCyanLightMatchesAccentToken` (old 0.62/0.115/222 ≠ new expected), `darkSoftTokenCarriesAlpha` (old alpha 41 ≠ 46), `lightSoftTokenCarriesAlpha` (old alpha 255 ≠ 31).

- [ ] **Step 3: Replace the `kLight` table in `core/src/ThemeTokens.cpp`**

Replace the entire `kLight` array initializer with EXACTLY this (values transcribed from `design_januspic_integration/assets/tokens.css`; `Press` = same as `Hover`; light `Soft`=alpha 0.12, `Line`=alpha 0.42):

```cpp
constexpr std::array<Oklch, kCount> kLight = {{
    /* Stage           */ {0.93,  0.004, 250, 1.0},
    /* StageEdge        */ {0.875, 0.005, 250, 1.0},
    /* Surface          */ {0.985, 0.002, 250, 1.0},
    /* SurfaceRaised    */ {1.0,   0.0,   0,   1.0},
    /* SurfaceSunken    */ {0.965, 0.003, 250, 1.0},
    /* SurfaceHover     */ {0.945, 0.004, 250, 1.0},
    /* SurfaceActive    */ {0.915, 0.005, 250, 1.0},
    /* Hairline         */ {0.90,  0.004, 250, 1.0},
    /* HairlineStrong   */ {0.82,  0.006, 250, 1.0},
    /* Text             */ {0.27,  0.012, 250, 1.0},
    /* TextMuted        */ {0.46,  0.012, 250, 1.0},
    /* TextFaint        */ {0.62,  0.010, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.0,   0,   1.0},
    /* AccentCyan       */ {0.575, 0.135, 232, 1.0},
    /* AccentCyanHover  */ {0.515, 0.135, 232, 1.0},
    /* AccentCyanPress  */ {0.515, 0.135, 232, 1.0},
    /* AccentCyanSoft   */ {0.575, 0.135, 232, 0.12},
    /* AccentCyanLine   */ {0.575, 0.135, 232, 0.42},
    /* AccentMagenta    */ {0.585, 0.205, 352, 1.0},
    /* AccentMagentaHov */ {0.525, 0.205, 352, 1.0},
    /* AccentMagentaPrs */ {0.525, 0.205, 352, 1.0},
    /* AccentMagentaSft */ {0.585, 0.205, 352, 0.12},
    /* AccentMagentaLin */ {0.585, 0.205, 352, 0.42},
    /* Success          */ {0.60,  0.15,  150, 1.0},
    /* Warning          */ {0.72,  0.15,  75,  1.0},
    /* Danger           */ {0.58,  0.20,  25,  1.0},
}};
```

- [ ] **Step 4: Replace the `kDark` table in `core/src/ThemeTokens.cpp`**

Replace the entire `kDark` array initializer with EXACTLY this (dark `Hairline`/`HairlineStrong` are white-with-alpha; `Soft`=alpha 0.18, `Line`=alpha 0.48; `Press`=`Hover`):

```cpp
constexpr std::array<Oklch, kCount> kDark = {{
    /* Stage           */ {0.185, 0.006, 250, 1.0},
    /* StageEdge        */ {0.115, 0.005, 250, 1.0},
    /* Surface          */ {0.175, 0.006, 250, 1.0},
    /* SurfaceRaised    */ {0.215, 0.008, 250, 1.0},
    /* SurfaceSunken    */ {0.135, 0.006, 250, 1.0},
    /* SurfaceHover     */ {0.255, 0.009, 250, 1.0},
    /* SurfaceActive    */ {0.305, 0.011, 250, 1.0},
    /* Hairline         */ {1.0,   0.0,   0,   0.09},
    /* HairlineStrong   */ {1.0,   0.0,   0,   0.17},
    /* Text             */ {0.945, 0.003, 250, 1.0},
    /* TextMuted        */ {0.72,  0.009, 250, 1.0},
    /* TextFaint        */ {0.55,  0.009, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.0,   0,   1.0},
    /* AccentCyan       */ {0.67,  0.135, 232, 1.0},
    /* AccentCyanHover  */ {0.74,  0.135, 232, 1.0},
    /* AccentCyanPress  */ {0.74,  0.135, 232, 1.0},
    /* AccentCyanSoft   */ {0.67,  0.135, 232, 0.18},
    /* AccentCyanLine   */ {0.67,  0.135, 232, 0.48},
    /* AccentMagenta    */ {0.66,  0.205, 352, 1.0},
    /* AccentMagentaHov */ {0.73,  0.205, 352, 1.0},
    /* AccentMagentaPrs */ {0.73,  0.205, 352, 1.0},
    /* AccentMagentaSft */ {0.66,  0.205, 352, 0.18},
    /* AccentMagentaLin */ {0.66,  0.205, 352, 0.48},
    /* Success          */ {0.70,  0.15,  150, 1.0},
    /* Warning          */ {0.78,  0.15,  75,  1.0},
    /* Danger           */ {0.66,  0.20,  25,  1.0},
}};
```

- [ ] **Step 5: Build + run to verify `ThemeTokens` PASSES**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThemeTokens
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThemeTokens$" --output-on-failure
```
Expected: PASS (7 of 7).

- [ ] **Step 6: Commit**

```bash
git add core/src/ThemeTokens.cpp tests/ThemeTokensTest.cpp
git commit -m "feat(theme): refresh token table to integration tokens.css (alpha soft/line, deeper accents)"
```

---

## Task 2: Full theme + regression gate

Confirm the runtime-computed theme tests still pass with the new values and nothing else regressed.

**Files:** none (verification only).

- [ ] **Step 1: Build everything**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
```
Expected: full build succeeds.

- [ ] **Step 2: Run the theme suites**

Run:
```
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Oklch|ThemeTypes|ThemeTokens|ThemeStyleSheet|ThemeService|ThemeToggleE2E|ThemeFonts" --output-on-failure
```
Expected: 7 passed, 0 failed. (`ThemeStyleSheet`, `ThemeService`, `ThemeToggleE2E` compute expectations from `tokenColor()` at runtime, so they adapt to the new values; `darkSoftAccentRendersAsRgba` still holds because dark `accent-soft` alpha 0.18 < 255.)

- [ ] **Step 3: Run the full suite (no regressions elsewhere)**

Run:
```
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
Expected: all tests pass (62/62 at time of writing). No non-theme suite asserts theme colors, so none should change.

- [ ] **Step 4: Confirm clean tree**

```bash
git status
```
Expected: clean (Task 1 committed the only changes).

---

## Self-Review (completed by plan author)

**1. Spec coverage:** 切片 0 of the spec = "update `ThemeTokens.cpp` to new tokens.css; reconcile the 3 deltas; update affected tests." Task 1 does exactly this with the full new tables; Task 2 is the regression gate (切片 0 验收). ✓

**2. Placeholder scan:** No TBD/TODO; both full tables and all three test edits are shown verbatim; exact commands + expected output. ✓

**3. Type/value consistency:** `ThemeToken` enum order is preserved (26 entries, same order as the existing `kLight`/`kDark`). `Press`=`Hover` applied consistently in both light and dark. Alpha test expectations match the table: light soft 0.12→`qRound(30.6)=31`, dark soft 0.18→`qRound(45.9)=46`. `accentCyanLightMatchesAccentToken` expected `(0.575,0.135,232)` matches the `kLight` AccentCyan entry. ✓
