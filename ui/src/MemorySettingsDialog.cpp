#include "MemorySettingsDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
struct PresetVals { int mb; int mp; };
PresetVals valuesFor(const QString& preset) {
    if (preset == QLatin1String("low"))         return {128, 16};
    if (preset == QLatin1String("performance")) return {512, 64};
    return {256, 32};   // balanced
}
}  // namespace

MemorySettingsDialog::MemorySettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("内存优化设置"));

    m_low         = new QRadioButton(QStringLiteral("省内存（缓存 128 MB，单图上限 16 MP）"), this);
    m_balanced    = new QRadioButton(QStringLiteral("平衡（缓存 256 MB，单图上限 32 MP）"), this);
    m_performance = new QRadioButton(QStringLiteral("流畅（缓存 512 MB，单图上限 64 MP）"), this);
    m_custom      = new QRadioButton(QStringLiteral("自定义"), this);

    m_budget = new QSpinBox(this);
    m_budget->setRange(64, 4096);
    m_budget->setSingleStep(64);
    m_budget->setSuffix(QStringLiteral(" MB"));
    m_maxmp = new QSpinBox(this);
    m_maxmp->setRange(4, 256);
    m_maxmp->setSuffix(QStringLiteral(" MP"));

    auto* customRow = new QHBoxLayout;
    customRow->addSpacing(20);
    customRow->addWidget(new QLabel(QStringLiteral("缓存"), this));
    customRow->addWidget(m_budget);
    customRow->addSpacing(12);
    customRow->addWidget(new QLabel(QStringLiteral("单图上限"), this));
    customRow->addWidget(m_maxmp);
    customRow->addStretch();

    auto* tip = new QLabel(
        QStringLiteral("超过“单图上限”的图不进缓存，改走异步加载（不卡，但翻页有短暂加载）。"), this);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("color:#888;"));

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* lay = new QVBoxLayout(this);
    lay->addWidget(m_low);
    lay->addWidget(m_balanced);
    lay->addWidget(m_performance);
    lay->addWidget(m_custom);
    lay->addLayout(customRow);
    lay->addWidget(tip);
    lay->addWidget(box);

    for (QRadioButton* r : {m_low, m_balanced, m_performance, m_custom})
        connect(r, &QRadioButton::toggled, this, &MemorySettingsDialog::syncEnabled);

    m_balanced->setChecked(true);
    syncEnabled();
}

void MemorySettingsDialog::syncEnabled() {
    const bool custom = m_custom->isChecked();
    m_budget->setEnabled(custom);
    m_maxmp->setEnabled(custom);
    if (!custom) {
        const PresetVals v = valuesFor(preset());
        m_budget->setValue(v.mb);
        m_maxmp->setValue(v.mp);
    }
}

void MemorySettingsDialog::setValues(const QString& preset, int budgetMB, int maxMP) {
    if (preset == QLatin1String("low"))              m_low->setChecked(true);
    else if (preset == QLatin1String("performance")) m_performance->setChecked(true);
    else if (preset == QLatin1String("custom"))      m_custom->setChecked(true);
    else                                             m_balanced->setChecked(true);
    if (preset == QLatin1String("custom")) {
        m_budget->setValue(budgetMB);
        m_maxmp->setValue(maxMP);
    }
    syncEnabled();
}

QString MemorySettingsDialog::preset() const {
    if (m_low->isChecked())         return QStringLiteral("low");
    if (m_performance->isChecked()) return QStringLiteral("performance");
    if (m_custom->isChecked())      return QStringLiteral("custom");
    return QStringLiteral("balanced");
}

int MemorySettingsDialog::budgetMB() const { return m_budget->value(); }
int MemorySettingsDialog::maxMP()    const { return m_maxmp->value(); }

}  // namespace janus::ui
