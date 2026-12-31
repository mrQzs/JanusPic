#pragma once

#include "janus/base/ConfigStore.h"
#include "janus/base/GlobalHotkeyManager.h"

#include <QCoreApplication>
#include <QKeyCombination>
#include <QKeySequence>
#include <QString>

namespace janus::ui {

struct ScreenshotHotkeySpec {
    bool    valid        = false;
    quint32 vk           = 0;
    quint32 modifiers    = 0;
    QString portableText;
    QString nativeText;
    QString rejectReason;
};

inline bool isStandaloneScreenshotModifierKey(int key) noexcept {
    switch (key) {
    case 0:
    case Qt::Key_unknown:
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
        return true;
    default:
        return false;
    }
}

inline Qt::Key normalizeCapturedScreenshotKey(int rawKey) noexcept {
    switch (rawKey) {
    case Qt::Key_Exclam:       return Qt::Key_1;
    case Qt::Key_At:           return Qt::Key_2;
    case Qt::Key_NumberSign:   return Qt::Key_3;
    case Qt::Key_Dollar:       return Qt::Key_4;
    case Qt::Key_Percent:      return Qt::Key_5;
    case Qt::Key_AsciiCircum:  return Qt::Key_6;
    case Qt::Key_Ampersand:    return Qt::Key_7;
    case Qt::Key_Asterisk:     return Qt::Key_8;
    case Qt::Key_ParenLeft:    return Qt::Key_9;
    case Qt::Key_ParenRight:   return Qt::Key_0;
    case Qt::Key_AsciiTilde:   return Qt::Key_QuoteLeft;
    case Qt::Key_Underscore:   return Qt::Key_Minus;
    case Qt::Key_Plus:         return Qt::Key_Equal;
    case Qt::Key_BraceLeft:    return Qt::Key_BracketLeft;
    case Qt::Key_BraceRight:   return Qt::Key_BracketRight;
    case Qt::Key_Bar:          return Qt::Key_Backslash;
    case Qt::Key_Colon:        return Qt::Key_Semicolon;
    case Qt::Key_QuoteDbl:     return Qt::Key_Apostrophe;
    case Qt::Key_Less:         return Qt::Key_Comma;
    case Qt::Key_Greater:      return Qt::Key_Period;
    case Qt::Key_Question:     return Qt::Key_Slash;
    case Qt::Key_Backtab:      return Qt::Key_Tab;
    case Qt::Key_Enter:        return Qt::Key_Return;
    case Qt::Key_SysReq:       return Qt::Key_Print;
    default:
        return Qt::Key(rawKey);
    }
}

inline bool isUnmodifiedGlobalScreenshotKeyAllowed(Qt::Key key) noexcept {
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return true;
    switch (key) {
    case Qt::Key_Print:
    case Qt::Key_Pause:
    case Qt::Key_ScrollLock:
    case Qt::Key_Insert:
        return true;
    default:
        return false;
    }
}

inline bool mapQtKeyToPortableVk(Qt::Key key, quint32& outVk) noexcept {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        outVk = quint32('A') + quint32(key - Qt::Key_A);
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        outVk = quint32('0') + quint32(key - Qt::Key_0);
        return true;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        outVk = 0x70u + quint32(key - Qt::Key_F1);
        return true;
    }
    switch (key) {
    case Qt::Key_Backspace:    outVk = 0x08u; return true;
    case Qt::Key_Tab:          outVk = 0x09u; return true;
    case Qt::Key_Return:       outVk = 0x0Du; return true;
    case Qt::Key_Pause:        outVk = 0x13u; return true;
    case Qt::Key_Space:        outVk = 0x20u; return true;
    case Qt::Key_PageUp:       outVk = 0x21u; return true;
    case Qt::Key_PageDown:     outVk = 0x22u; return true;
    case Qt::Key_End:          outVk = 0x23u; return true;
    case Qt::Key_Home:         outVk = 0x24u; return true;
    case Qt::Key_Left:         outVk = 0x25u; return true;
    case Qt::Key_Up:           outVk = 0x26u; return true;
    case Qt::Key_Right:        outVk = 0x27u; return true;
    case Qt::Key_Down:         outVk = 0x28u; return true;
    case Qt::Key_Print:        outVk = 0x2Cu; return true;
    case Qt::Key_Insert:       outVk = 0x2Du; return true;
    case Qt::Key_Delete:       outVk = 0x2Eu; return true;
    case Qt::Key_ScrollLock:   outVk = 0x91u; return true;
    case Qt::Key_Semicolon:    outVk = 0xBAu; return true;
    case Qt::Key_Equal:        outVk = 0xBBu; return true;
    case Qt::Key_Comma:        outVk = 0xBCu; return true;
    case Qt::Key_Minus:        outVk = 0xBDu; return true;
    case Qt::Key_Period:       outVk = 0xBEu; return true;
    case Qt::Key_Slash:        outVk = 0xBFu; return true;
    case Qt::Key_QuoteLeft:    outVk = 0xC0u; return true;
    case Qt::Key_BracketLeft:  outVk = 0xDBu; return true;
    case Qt::Key_Backslash:    outVk = 0xDCu; return true;
    case Qt::Key_BracketRight: outVk = 0xDDu; return true;
    case Qt::Key_Apostrophe:   outVk = 0xDEu; return true;
    default:
        return false;
    }
}

inline quint32 mapQtModifiersToGlobalHotkey(Qt::KeyboardModifiers mods) noexcept {
    quint32 out = 0;
#ifdef Q_OS_MACOS
    // Qt maps PortableText "Ctrl" to Command (cmdKey -> GlobalHotkeyManager::Win)
    // and PortableText "Meta" to physical Control (controlKey -> GlobalHotkeyManager::Control).
    if (mods & Qt::ControlModifier) out |= janus::base::GlobalHotkeyManager::Win;
    if (mods & Qt::MetaModifier)    out |= janus::base::GlobalHotkeyManager::Control;
#else
    if (mods & Qt::ControlModifier) out |= janus::base::GlobalHotkeyManager::Control;
    if (mods & Qt::MetaModifier)    out |= janus::base::GlobalHotkeyManager::Win;
#endif
    if (mods & Qt::AltModifier)     out |= janus::base::GlobalHotkeyManager::Alt;
    if (mods & Qt::ShiftModifier)   out |= janus::base::GlobalHotkeyManager::Shift;
    return out;
}

inline ScreenshotHotkeySpec parseScreenshotHotkeyCombination(QKeyCombination comb) {
    ScreenshotHotkeySpec spec;
    const Qt::KeyboardModifiers cleanMods = comb.keyboardModifiers()
        & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    if (isStandaloneScreenshotModifierKey(int(comb.key()))) {
        spec.rejectReason = qtTrId("请继续按下主键完成快捷键录制");
        return spec;
    }
    const Qt::Key cleanKey = normalizeCapturedScreenshotKey(int(comb.key()));
    if (!mapQtKeyToPortableVk(cleanKey, spec.vk)) {
        spec.rejectReason = qtTrId("不支持将该按键设为全局截图快捷键");
        return spec;
    }
    const bool hasCommandMod =
        (cleanMods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != 0;
    if (!isUnmodifiedGlobalScreenshotKeyAllowed(cleanKey) && !hasCommandMod) {
        spec.rejectReason =
            qtTrId("全局截图快捷键需包含 Ctrl / Alt / Win，或使用 F1–F12 / PrintScreen");
        return spec;
    }
    spec.modifiers = mapQtModifiersToGlobalHotkey(cleanMods);
    const QKeySequence seq(QKeyCombination(cleanMods, cleanKey));
    spec.portableText = seq.toString(QKeySequence::PortableText);
    spec.nativeText   = seq.toString(QKeySequence::NativeText);
    spec.valid        = !spec.portableText.isEmpty();
    return spec;
}

inline ScreenshotHotkeySpec defaultScreenshotHotkeySpec() {
    return parseScreenshotHotkeyCombination(
        QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_S));
}

inline ScreenshotHotkeySpec parseScreenshotHotkeyText(const QString& rawText) {
    const QString trimmed = rawText.trimmed();
    const QString lower = trimmed.toLower();
    if (lower == QLatin1String("ctrl_shift_s")) {
        return parseScreenshotHotkeyCombination(
            QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_S));
    }
    if (lower == QLatin1String("f1")) {
        return parseScreenshotHotkeyCombination(QKeyCombination(Qt::NoModifier, Qt::Key_F1));
    }
    if (lower == QLatin1String("alt_a")) {
        return parseScreenshotHotkeyCombination(QKeyCombination(Qt::AltModifier, Qt::Key_A));
    }
    if (lower == QLatin1String("ctrl_alt_s")) {
        return parseScreenshotHotkeyCombination(
            QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_S));
    }

    QKeySequence seq = QKeySequence::fromString(trimmed, QKeySequence::PortableText);
    if (seq.isEmpty())
        seq = QKeySequence::fromString(trimmed, QKeySequence::NativeText);
    if (seq.count() != 1) {
        ScreenshotHotkeySpec invalid;
        invalid.rejectReason = qtTrId("全局截图快捷键仅支持单组组合键");
        return invalid;
    }
    return parseScreenshotHotkeyCombination(seq[0]);
}

inline QString presetIdForScreenshotHotkey(const QString& portableText) {
    const ScreenshotHotkeySpec spec = parseScreenshotHotkeyText(portableText);
    if (!spec.valid) return QStringLiteral("ctrl_shift_s");
    if (spec.portableText.compare(QLatin1String("Ctrl+Shift+S"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("ctrl_shift_s");
    if (spec.portableText.compare(QLatin1String("F1"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("f1");
    if (spec.portableText.compare(QLatin1String("Alt+A"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("alt_a");
    if (spec.portableText.compare(QLatin1String("Ctrl+Alt+S"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("ctrl_alt_s");
    return QStringLiteral("custom");
}

inline ScreenshotHotkeySpec resolveConfiguredScreenshotHotkey(
    const janus::base::IConfigStore* cfg) {
    if (!cfg) return defaultScreenshotHotkeySpec();
    const QString preset =
        cfg->get(QStringLiteral("screenshot/globalHotkeyPreset"),
                 QStringLiteral("ctrl_shift_s")).toString().trimmed();
    if (preset.compare(QLatin1String("custom"), Qt::CaseInsensitive) == 0) {
        const QString customSeq =
            cfg->get(QStringLiteral("screenshot/globalHotkeySequence")).toString().trimmed();
        const ScreenshotHotkeySpec parsed = parseScreenshotHotkeyText(customSeq);
        if (parsed.valid) return parsed;
        return defaultScreenshotHotkeySpec();
    }
    const ScreenshotHotkeySpec parsed = parseScreenshotHotkeyText(preset);
    return parsed.valid ? parsed : defaultScreenshotHotkeySpec();
}

inline ScreenshotHotkeySpec writeConfiguredScreenshotHotkey(
    janus::base::IConfigStore* cfg, const QString& text) {
    const ScreenshotHotkeySpec spec = parseScreenshotHotkeyText(text);
    if (!spec.valid || !cfg) return spec;
    const QString presetId = presetIdForScreenshotHotkey(spec.portableText);
    cfg->set(QStringLiteral("screenshot/globalHotkeyPreset"), presetId);
    if (presetId == QLatin1String("custom")) {
        cfg->set(QStringLiteral("screenshot/globalHotkeySequence"), spec.portableText);
    } else {
        cfg->remove(QStringLiteral("screenshot/globalHotkeySequence"));
    }
    return spec;
}

}  // namespace janus::ui
