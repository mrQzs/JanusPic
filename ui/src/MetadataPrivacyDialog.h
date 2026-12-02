#pragma once

#include "janus/core/MetadataPrivacy.h"
#include "janus/ui/janus_ui_export.h"

#include <QDialog>
#include <QString>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace janus::ui {

// F30: Lossless privacy metadata stripper (GPS-only or all privacy) and common
// EXIF editor (DateTimeOriginal, Orientation, Artist, Copyright, Description)
// for JPEG / PNG / WebP files without re-encoding pixels.
class JANUS_UI_API MetadataPrivacyDialog final : public QDialog {
    Q_OBJECT
public:
    explicit MetadataPrivacyDialog(const QString& filePath, QWidget* parent = nullptr);
    ~MetadataPrivacyDialog() override = default;

    bool modifiedInPlace() const noexcept { return m_modifiedInPlace; }
    QString lastSavedPath() const { return m_lastSavedPath; }

    // Test hook: replaces QFileDialog::getSaveFileName for non-modal automated tests.
    void setCopyPathProviderForTest(std::function<QString(const QString&)> provider);

    QComboBox*   stripModeCombo() const noexcept { return m_stripModeCombo; }
    QPushButton* stripCopyButton() const noexcept { return m_stripCopyBtn; }
    QPushButton* stripInPlaceButton() const noexcept { return m_stripInPlaceBtn; }
    QLineEdit*   dateTimeEdit() const noexcept { return m_dateTimeEdit; }
    QComboBox*   orientationCombo() const noexcept { return m_orientationCombo; }
    QLineEdit*   artistEdit() const noexcept { return m_artistEdit; }
    QLineEdit*   copyrightEdit() const noexcept { return m_copyrightEdit; }
    QLineEdit*   descriptionEdit() const noexcept { return m_descEdit; }
    QCheckBox*   removeGpsCheck() const noexcept { return m_removeGpsCheck; }
    QPushButton* editCopyButton() const noexcept { return m_editCopyBtn; }
    QPushButton* editInPlaceButton() const noexcept { return m_editInPlaceBtn; }
    QLabel*      gpsBadgeLabel() const noexcept { return m_gpsBadge; }
    QLabel*      statusLabel() const noexcept { return m_statusLabel; }

signals:
    void fileModifiedInPlace(const QString& filePath);
    void copySaved(const QString& targetPath);

protected:
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    void reloadFields();
    QString suggestCopyPath(const QString& suffixTag) const;
    QString pickCopyTarget(const QString& suffixTag);
    void runStrip(bool inPlace);
    void runEdit(bool inPlace);
    void setStatusMessage(const QString& text, bool isError);

    QString m_filePath;
    janus::core::ExifEditableFields m_fields;
    bool m_applyingTheme = false;
    bool m_modifiedInPlace = false;
    QString m_lastSavedPath;
    std::function<QString(const QString&)> m_copyPathProvider;

    QLabel*      m_fileLabel = nullptr;
    QLabel*      m_gpsBadge = nullptr;
    QComboBox*   m_stripModeCombo = nullptr;
    QPushButton* m_stripCopyBtn = nullptr;
    QPushButton* m_stripInPlaceBtn = nullptr;
    QLineEdit*   m_dateTimeEdit = nullptr;
    QComboBox*   m_orientationCombo = nullptr;
    QLineEdit*   m_artistEdit = nullptr;
    QLineEdit*   m_copyrightEdit = nullptr;
    QLineEdit*   m_descEdit = nullptr;
    QCheckBox*   m_removeGpsCheck = nullptr;
    QPushButton* m_editCopyBtn = nullptr;
    QPushButton* m_editInPlaceBtn = nullptr;
    QLabel*      m_statusLabel = nullptr;
};

}  // namespace janus::ui
