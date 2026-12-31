#include "MetadataPrivacyDialog.h"

#include "ConfirmDialog.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/ThemeTypes.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

MetadataPrivacyDialog::MetadataPrivacyDialog(const QString& filePath, QWidget* parent)
    : QDialog(parent), m_filePath(filePath) {
    setObjectName(QStringLiteral("metadataPrivacyDialog"));
    setWindowTitle(qtTrId("隐私擦除与 EXIF 编辑"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    resize(560, 480);
    setMinimumWidth(480);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    // Header: target file + GPS badge
    auto* headRow = new QHBoxLayout;
    headRow->setSpacing(8);
    m_fileLabel = new QLabel(QFileInfo(m_filePath).fileName(), this);
    m_fileLabel->setObjectName(QStringLiteral("metaFileLabel"));
    QFont hf = m_fileLabel->font();
    hf.setBold(true);
    m_fileLabel->setFont(hf);
    m_fileLabel->setToolTip(QDir::toNativeSeparators(m_filePath));

    m_gpsBadge = new QLabel(this);
    m_gpsBadge->setObjectName(QStringLiteral("metaGpsBadge"));

    headRow->addWidget(m_fileLabel, 1);
    headRow->addWidget(m_gpsBadge);
    root->addLayout(headRow);

    // Section 1: Lossless privacy stripping
    auto* stripBox = new QGroupBox(qtTrId("一键无损隐私擦除（不重编码像素）"), this);
    auto* stripLay = new QVBoxLayout(stripBox);
    stripLay->setSpacing(8);

    m_stripModeCombo = new QComboBox(stripBox);
    m_stripModeCombo->setObjectName(QStringLiteral("metaStripModeCombo"));
    m_stripModeCombo->setAccessibleName(qtTrId("隐私擦除模式"));
    m_stripModeCombo->addItem(qtTrId("仅抹除 GPS 定位（保留拍摄参数）"),
                              int(janus::core::PrivacyStripMode::StripGpsOnly));
    m_stripModeCombo->addItem(qtTrId("抹除全部隐私元数据（保留色彩配置与画面方向）"),
                              int(janus::core::PrivacyStripMode::StripAllPrivacy));

    auto* stripBtnRow = new QHBoxLayout;
    stripBtnRow->setSpacing(8);
    m_stripCopyBtn = new QPushButton(qtTrId("另存纯净副本…"), stripBox);
    m_stripCopyBtn->setObjectName(QStringLiteral("metaStripCopyBtn"));
    m_stripCopyBtn->setAccessibleName(qtTrId("另存无损擦除后的纯净副本"));
    m_stripInPlaceBtn = new QPushButton(qtTrId("无损擦除原图"), stripBox);
    m_stripInPlaceBtn->setObjectName(QStringLiteral("metaStripInPlaceBtn"));
    m_stripInPlaceBtn->setAccessibleName(qtTrId("无损擦除原图隐私元数据"));

    stripBtnRow->addWidget(m_stripCopyBtn);
    stripBtnRow->addWidget(m_stripInPlaceBtn);
    stripBtnRow->addStretch(1);

    stripLay->addWidget(m_stripModeCombo);
    stripLay->addLayout(stripBtnRow);
    root->addWidget(stripBox);

    // Section 2: Common EXIF editing
    auto* editBox = new QGroupBox(qtTrId("常用 EXIF 编辑（无损写回）"), this);
    auto* editLay = new QVBoxLayout(editBox);
    editLay->setSpacing(8);

    auto* form = new QFormLayout;
    form->setSpacing(8);

    m_dateTimeEdit = new QLineEdit(editBox);
    m_dateTimeEdit->setObjectName(QStringLiteral("metaDateTimeEdit"));
    m_dateTimeEdit->setAccessibleName(qtTrId("拍摄时间"));
    m_dateTimeEdit->setPlaceholderText(QStringLiteral("YYYY:MM:DD HH:MM:SS"));

    m_orientationCombo = new QComboBox(editBox);
    m_orientationCombo->setObjectName(QStringLiteral("metaOrientationCombo"));
    m_orientationCombo->setAccessibleName(qtTrId("画面方向"));
    m_orientationCombo->addItem(qtTrId("未指定（清除方向标签）"), 0);
    m_orientationCombo->addItem(qtTrId("1 · 正常"), 1);
    m_orientationCombo->addItem(qtTrId("6 · 顺时针旋转 90°"), 6);
    m_orientationCombo->addItem(qtTrId("3 · 旋转 180°"), 3);
    m_orientationCombo->addItem(qtTrId("8 · 逆时针旋转 90°"), 8);
    m_orientationCombo->addItem(qtTrId("2 · 水平翻转"), 2);
    m_orientationCombo->addItem(qtTrId("4 · 垂直翻转"), 4);
    m_orientationCombo->addItem(qtTrId("5 · 顺时针 90° 并翻转"), 5);
    m_orientationCombo->addItem(qtTrId("7 · 逆时针 90° 并翻转"), 7);

    m_artistEdit = new QLineEdit(editBox);
    m_artistEdit->setObjectName(QStringLiteral("metaArtistEdit"));
    m_artistEdit->setAccessibleName(qtTrId("作者"));

    m_copyrightEdit = new QLineEdit(editBox);
    m_copyrightEdit->setObjectName(QStringLiteral("metaCopyrightEdit"));
    m_copyrightEdit->setAccessibleName(qtTrId("版权"));

    m_descEdit = new QLineEdit(editBox);
    m_descEdit->setObjectName(QStringLiteral("metaDescriptionEdit"));
    m_descEdit->setAccessibleName(qtTrId("图片描述"));

    form->addRow(qtTrId("拍摄时间"), m_dateTimeEdit);
    form->addRow(qtTrId("画面方向"), m_orientationCombo);
    form->addRow(qtTrId("作者"), m_artistEdit);
    form->addRow(qtTrId("版权"), m_copyrightEdit);
    form->addRow(qtTrId("描述"), m_descEdit);
    editLay->addLayout(form);

    m_removeGpsCheck = new QCheckBox(qtTrId("保存时同时抹除 GPS 定位"), editBox);
    m_removeGpsCheck->setObjectName(QStringLiteral("metaRemoveGpsCheck"));
    m_removeGpsCheck->setAccessibleName(qtTrId("保存时同时抹除 GPS 定位"));
    editLay->addWidget(m_removeGpsCheck);

    auto* editBtnRow = new QHBoxLayout;
    editBtnRow->setSpacing(8);
    m_editCopyBtn = new QPushButton(qtTrId("另存编辑副本…"), editBox);
    m_editCopyBtn->setObjectName(QStringLiteral("metaEditCopyBtn"));
    m_editCopyBtn->setAccessibleName(qtTrId("另存修改 EXIF 后的副本"));
    m_editInPlaceBtn = new QPushButton(qtTrId("无损写回原图"), editBox);
    m_editInPlaceBtn->setObjectName(QStringLiteral("metaEditInPlaceBtn"));
    m_editInPlaceBtn->setAccessibleName(qtTrId("无损写回 EXIF 到原图"));
    editBtnRow->addWidget(m_editCopyBtn);
    editBtnRow->addWidget(m_editInPlaceBtn);
    editBtnRow->addStretch(1);
    editLay->addLayout(editBtnRow);
    root->addWidget(editBox);

    // Status + close row
    auto* footRow = new QHBoxLayout;
    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("metaStatusLabel"));
    m_statusLabel->setWordWrap(true);
    auto* closeBtn = new QPushButton(qtTrId("关闭"), this);
    closeBtn->setObjectName(QStringLiteral("metaCloseBtn"));
    closeBtn->setAutoDefault(false);
    footRow->addWidget(m_statusLabel, 1);
    footRow->addWidget(closeBtn);
    root->addLayout(footRow);

    connect(m_stripCopyBtn, &QPushButton::clicked, this, [this] { runStrip(false); });
    connect(m_stripInPlaceBtn, &QPushButton::clicked, this, [this] { runStrip(true); });
    connect(m_editCopyBtn, &QPushButton::clicked, this, [this] { runEdit(false); });
    connect(m_editInPlaceBtn, &QPushButton::clicked, this, [this] { runEdit(true); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    reloadFields();
    applyTheme();
}

void MetadataPrivacyDialog::setCopyPathProviderForTest(
    std::function<QString(const QString&)> provider) {
    m_copyPathProvider = std::move(provider);
}

void MetadataPrivacyDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange) {
        applyTheme();
    }
}

void MetadataPrivacyDialog::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto mode = themeModeOf(this);
    const QColor bg = janus::uikit::tokenColor(janus::plugin::ThemeToken::Surface, mode);
    const QColor text = janus::uikit::tokenColor(janus::plugin::ThemeToken::Text, mode);
    const QColor border = janus::uikit::tokenColor(janus::plugin::ThemeToken::Hairline, mode);
    const QColor accent = janus::uikit::tokenColor(janus::plugin::ThemeToken::AccentCyan, mode);
    const QColor onAccent = janus::uikit::tokenColor(janus::plugin::ThemeToken::TextOnAccent, mode);

    const QString qss = QStringLiteral(
        "QDialog#metadataPrivacyDialog { background:%1; color:%2; }"
        "QGroupBox { border:1px solid %3; border-radius:6px; margin-top:8px; padding-top:8px; font-weight:600; }"
        "QPushButton#metaStripCopyBtn, QPushButton#metaEditInPlaceBtn {"
        "  background:%4; color:%5; border:none; border-radius:5px; padding:5px 12px; font-weight:600; }"
    ).arg(bg.name(), text.name(), border.name(), accent.name(), onAccent.name());
    if (styleSheet() != qss) setStyleSheet(qss);
    m_applyingTheme = false;
}

void MetadataPrivacyDialog::reloadFields() {
    m_fields = janus::core::readEditableExif(m_filePath);
    const bool ok = m_fields.supported;

    m_stripModeCombo->setEnabled(ok);
    m_stripCopyBtn->setEnabled(ok);
    m_stripInPlaceBtn->setEnabled(ok);
    m_dateTimeEdit->setEnabled(ok);
    m_orientationCombo->setEnabled(ok);
    m_artistEdit->setEnabled(ok);
    m_copyrightEdit->setEnabled(ok);
    m_descEdit->setEnabled(ok);
    m_removeGpsCheck->setEnabled(ok);
    m_editCopyBtn->setEnabled(ok);
    m_editInPlaceBtn->setEnabled(ok);

    if (!ok) {
        m_gpsBadge->setText(qtTrId("格式不支持无损编辑"));
        setStatusMessage(qtTrId("仅支持 JPEG / PNG / WebP 无损元数据擦除与 EXIF 编辑。"), true);
        return;
    }

    const auto mode = themeModeOf(this);
    if (m_fields.hasGps) {
        m_gpsBadge->setText(qtTrId("含 GPS 定位"));
        const QColor warn = janus::uikit::tokenColor(janus::plugin::ThemeToken::Danger, mode);
        m_gpsBadge->setStyleSheet(QStringLiteral("color:%1; font-weight:600;").arg(warn.name()));
        m_removeGpsCheck->setChecked(true);
    } else {
        m_gpsBadge->setText(qtTrId("无 GPS 定位"));
        const QColor okClr = janus::uikit::tokenColor(janus::plugin::ThemeToken::Success, mode);
        m_gpsBadge->setStyleSheet(QStringLiteral("color:%1; font-weight:600;").arg(okClr.name()));
        m_removeGpsCheck->setChecked(false);
    }

    m_dateTimeEdit->setText(m_fields.dateTimeOriginal);
    const int idx = m_orientationCombo->findData(m_fields.orientation);
    m_orientationCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    m_artistEdit->setText(m_fields.artist);
    m_copyrightEdit->setText(m_fields.copyright);
    m_descEdit->setText(m_fields.description);
}

QString MetadataPrivacyDialog::suggestCopyPath(const QString& suffixTag) const {
    const QFileInfo fi(m_filePath);
    const QString ext = fi.suffix().isEmpty() ? QStringLiteral("jpg") : fi.suffix();
    return fi.dir().filePath(QStringLiteral("%1_%2.%3").arg(fi.completeBaseName(), suffixTag, ext));
}

QString MetadataPrivacyDialog::pickCopyTarget(const QString& suffixTag) {
    const QString suggested = suggestCopyPath(suffixTag);
    if (m_copyPathProvider) return m_copyPathProvider(suggested);
    const QString ext = QFileInfo(m_filePath).suffix().toLower();
    const QString filter = QStringLiteral("*.%1").arg(ext.isEmpty() ? QStringLiteral("jpg") : ext);
    return QFileDialog::getSaveFileName(this, qtTrId("另存副本"), suggested, filter);
}

void MetadataPrivacyDialog::setStatusMessage(const QString& text, bool isError) {
    const auto mode = themeModeOf(this);
    const QColor clr = janus::uikit::tokenColor(
        isError ? janus::plugin::ThemeToken::Danger : janus::plugin::ThemeToken::TextMuted, mode);
    m_statusLabel->setStyleSheet(QStringLiteral("color:%1;").arg(clr.name()));
    m_statusLabel->setText(text);
}

void MetadataPrivacyDialog::runStrip(bool inPlace) {
    const QString target = inPlace ? m_filePath : pickCopyTarget(QStringLiteral("clean"));
    if (target.isEmpty()) return;

    const auto mode = static_cast<janus::core::PrivacyStripMode>(
        m_stripModeCombo->currentData().toInt());
    const auto res = janus::core::stripPrivacyMetadata(m_filePath, target, mode);
    if (!res.ok) {
        setStatusMessage(res.error, true);
        return;
    }

    m_lastSavedPath = target;
    if (inPlace) {
        m_modifiedInPlace = true;
        reloadFields();
        setStatusMessage(res.modified ? qtTrId("已无损擦除原图隐私元数据。")
                                      : qtTrId("原图已不含目标隐私元数据。"), false);
        emit fileModifiedInPlace(m_filePath);
    } else {
        setStatusMessage(qtTrId("已无损保存纯净副本：%1").arg(QFileInfo(target).fileName()), false);
        emit copySaved(target);
    }
}

void MetadataPrivacyDialog::runEdit(bool inPlace) {
    const QString dt = m_dateTimeEdit->text().trimmed();
    if (!dt.isEmpty() && !janus::core::isValidExifDateTime(dt)) {
        setStatusMessage(qtTrId("拍摄时间格式无效，应为 YYYY:MM:DD HH:MM:SS。"), true);
        return;
    }

    const QString target = inPlace ? m_filePath : pickCopyTarget(QStringLiteral("exif"));
    if (target.isEmpty()) return;

    janus::core::ExifEditRequest req;
    req.dateTimeOriginal = dt;
    req.orientation      = m_orientationCombo->currentData().toInt();
    req.artist           = m_artistEdit->text().trimmed();
    req.copyright        = m_copyrightEdit->text().trimmed();
    req.description      = m_descEdit->text().trimmed();
    req.removeGps        = m_removeGpsCheck->isChecked();

    const auto res = janus::core::editExifMetadata(m_filePath, target, req);
    if (!res.ok) {
        setStatusMessage(res.error, true);
        return;
    }

    m_lastSavedPath = target;
    if (inPlace) {
        m_modifiedInPlace = true;
        reloadFields();
        setStatusMessage(qtTrId("已无损写回 EXIF 信息到原图。"), false);
        emit fileModifiedInPlace(m_filePath);
    } else {
        setStatusMessage(qtTrId("已无损保存编辑副本：%1").arg(QFileInfo(target).fileName()), false);
        emit copySaved(target);
    }
}

}  // namespace janus::ui
