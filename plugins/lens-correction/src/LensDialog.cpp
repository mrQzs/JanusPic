#include <QCoreApplication>
#include "LensDialog.h"

#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"

#include <QComboBox>
#include <QCompleter>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace lens {

namespace {
QString lensName(const Lens* lens) {
    return lens->model.startsWith(lens->maker, Qt::CaseInsensitive) ? lens->model
                                                                    : lens->maker + QLatin1Char(' ') + lens->model;
}
}  // namespace

LensDialog::LensDialog(const QImage& source, const ShotInfo& shot, QWidget* parent)
    : QDialog(parent), m_source(source), m_shot(shot) {
    setObjectName(QStringLiteral("lensDialog"));
    setWindowTitle(qtTrId("镜头校正"));
    janus::uikit::fitDialogToScreen(this, QSize(1120, 720), QSize(900, 600));
    m_previewBase = source.width() > 900 || source.height() > 640
        ? source.scaled(900, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    const Database& db = Database::builtin();
    m_camera = db.findCamera(shot.make, shot.model);
    m_crop = m_camera ? m_camera->crop : 1.0;
    const auto matches = db.findLenses(m_camera, shot.lens, shot.focal);
    m_autoLens = matches.isEmpty() ? nullptr : matches.front().lens;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("lensPreview"));
    m_preview->setMinimumSize(240, 180);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_preview->setAlignment(Qt::AlignCenter);
    stageLay->addWidget(m_preview, 1);
    m_compare = new janus::uikit::CompareSegment(
        {QStringLiteral("lensViewBefore"), QStringLiteral("lensViewCompare"), QStringLiteral("lensViewAfter")}, stage);
    connect(m_compare, &janus::uikit::CompareSegment::currentChanged, this, [this](int) { updatePreview(); });
    m_tag = new janus::uikit::StageTag(stage);
    body->addWidget(stage, 1);

    auto* panel = new janus::uikit::EditPanel(this);
    panel->setFixedWidth(380);
    body->addWidget(panel);

    auto* found = new janus::uikit::EditSection(qtTrId("识别结果"), panel);
    m_match = new janus::uikit::EditNote(found);
    m_match->setObjectName(QStringLiteral("lensMatchNote"));
    found->addWidget(m_match);
    m_lensBox = new QComboBox(found);
    m_lensBox->setObjectName(QStringLiteral("lensChoice"));
    m_lensBox->setAccessibleName(qtTrId("镜头配置"));
    m_lensBox->setEditable(true);
    m_lensBox->setInsertPolicy(QComboBox::NoInsert);
    m_lensBox->addItem(m_autoLens ? qtTrId("自动匹配") : qtTrId("手动选择…"));
    m_choices = db.lensesFor(m_camera);
    for (const Lens* lens : std::as_const(m_choices)) m_lensBox->addItem(lensName(lens));
    m_lensBox->completer()->setFilterMode(Qt::MatchContains);
    m_lensBox->completer()->setCompletionMode(QCompleter::PopupCompletion);
    m_lensBox->setToolTip(qtTrId("镜头配置来自内置的 lensfun 镜头库"));
    connect(m_lensBox, &QComboBox::activated, this, [this](int index) {
        if (index <= 0) selectLens(m_autoLens, false);
        else selectLens(m_choices.value(index - 1), true);
    });
    found->addRow(qtTrId("配置"), m_lensBox);
    panel->addSection(found);

    auto* fixes = new janus::uikit::EditSection(qtTrId("校正"), panel);
    const auto toggle = [this, fixes](const QString& label, const QString& name) {
        auto* seg = new janus::uikit::EditSegment({qtTrId("关"), qtTrId("开")},
                                               {name + QStringLiteral("Off"), name + QStringLiteral("On")}, fixes);
        seg->setObjectName(name);
        seg->setAccessibleName(label);
        seg->setCurrent(1);
        connect(seg, &janus::uikit::EditSegment::currentChanged, this, [this](int) { refresh(); });
        fixes->addRow(label, seg);
        return seg;
    };
    m_distortion = toggle(qtTrId("畸变"), QStringLiteral("lensDistortion"));
    m_vignetting = toggle(qtTrId("暗角"), QStringLiteral("lensVignetting"));
    m_tca = toggle(qtTrId("色差"), QStringLiteral("lensTca"));
    auto* amountLay = new QHBoxLayout;
    auto* amount = new janus::uikit::JanusSlider(Qt::Horizontal, fixes);
    amount->setKnobStyle(janus::uikit::JanusSlider::KnobStyle::Outline);
    amount->setRange(0, 100);
    amount->setValue(40);
    amount->setObjectName(QStringLiteral("lensVignetteAmount"));
    amount->setAccessibleName(qtTrId("暗角强度"));
    m_amount = amount;
    m_amountValue = new QLabel(QStringLiteral("40%"), fixes);
    amountLay->addWidget(m_amount, 1);
    amountLay->addWidget(m_amountValue);
    m_amountRow = fixes->addRow(qtTrId("强度"), amountLay);
    connect(m_amount, &QSlider::valueChanged, this, [this](int v) {
        m_amountValue->setText(QStringLiteral("%1%").arg(v));
        updatePreview();
    });
    fixes->setNote(qtTrId("网格用于检查直线"));
    panel->addSection(fixes);

    auto* footer = new janus::uikit::EditFooter(this);
    footer->setHistoryVisible(false);
    footer->applySaveAsButton()->hide();
    root->addWidget(footer);
    connect(footer->resetButton(), &QPushButton::clicked, this, [this] {
        m_lensBox->setCurrentIndex(0);
        selectLens(m_autoLens, false);
        for (auto* seg : {m_distortion, m_vignetting, m_tca}) seg->setCurrent(1);
        m_amount->setValue(40);
        refresh();
    });
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, &QDialog::accept);

    selectLens(m_autoLens, false);
}

void LensDialog::selectLens(const Lens* lens, bool manual) {
    m_lens = lens;
    m_manual = manual && lens;
    refresh();
}

QVariantMap LensDialog::params() const {
    double focal = m_shot.focal;
    if (focal <= 0 && m_lens && m_lens->minFocal == m_lens->maxFocal) focal = m_lens->minFocal;   // 定焦头没写焦距
    return {{QStringLiteral("lensMaker"), m_lens ? m_lens->maker : QString()},
            {QStringLiteral("lensModel"), m_lens ? m_lens->model : QString()},
            {QStringLiteral("crop"), m_crop},
            {QStringLiteral("focal"), focal},
            {QStringLiteral("aperture"), m_shot.aperture},
            {QStringLiteral("distance"), m_shot.distance},
            {QStringLiteral("distortion"), m_distortion->isEnabled() && m_distortion->current() == 1},
            {QStringLiteral("tca"), m_tca->isEnabled() && m_tca->current() == 1},
            {QStringLiteral("vignetting"), m_vignetting->current() == 1},
            {QStringLiteral("manualVignette"), m_lens ? 0.0 : m_amount->value() / 100.0}};
}

void LensDialog::setInitialState(const QVariantMap& p) {
    m_shot.focal = p.value(QStringLiteral("focal"), m_shot.focal).toDouble();
    m_shot.aperture = p.value(QStringLiteral("aperture"), m_shot.aperture).toDouble();
    m_shot.distance = p.value(QStringLiteral("distance"), m_shot.distance).toDouble();
    m_crop = p.value(QStringLiteral("crop"), m_crop).toDouble();
    const Lens* lens = Database::builtin().lens(p.value(QStringLiteral("lensMaker")).toString(),
                                                p.value(QStringLiteral("lensModel")).toString());
    const int at = int(m_choices.indexOf(lens));
    if (lens && lens != m_autoLens && at >= 0) m_lensBox->setCurrentIndex(at + 1);
    m_distortion->setCurrent(p.value(QStringLiteral("distortion"), true).toBool() ? 1 : 0);
    m_tca->setCurrent(p.value(QStringLiteral("tca"), true).toBool() ? 1 : 0);
    m_vignetting->setCurrent(p.value(QStringLiteral("vignetting"), true).toBool() ? 1 : 0);
    if (!lens) m_amount->setValue(qRound(p.value(QStringLiteral("manualVignette"), 0.4).toDouble() * 100));
    selectLens(lens, lens && lens != m_autoLens);
}

void LensDialog::refresh() {
    const Profile profile = LensOperation::profileFor(params());
    const auto mm = [](double v) { return QLocale().toString(v, 'g', 4); };
    if (m_lens && m_manual) {
        m_match->setMessage(qtTrId("手动选择"), QStringLiteral("：%1").arg(lensName(m_lens)), janus::uikit::EditNote::Tone::Info);
    } else if (m_lens) {
        QString text = QStringLiteral("：");
        const QString camera = m_camera ? m_camera->displayName : m_shot.model;
        if (!camera.isEmpty()) text += camera + QStringLiteral(" · ");
        text += lensName(m_lens);
        if (m_shot.focal > 0) text += QStringLiteral(" · %1 mm").arg(mm(m_shot.focal));
        m_match->setMessage(qtTrId("已匹配"), text, janus::uikit::EditNote::Tone::Ok);
    } else {
        m_match->setMessage(qtTrId("没有找到这支镜头的配置"), qtTrId("：可以手动选择相近的镜头，或只校正暗角。"),
                            janus::uikit::EditNote::Tone::Warn);
    }
    m_distortion->setEnabled(profile.hasDistortion());
    m_tca->setEnabled(profile.hasTca());
    m_vignetting->setEnabled(!m_lens || profile.hasVignetting);
    m_amountRow->setVisible(!m_lens);
    setProperty("lensMatched", m_lens != nullptr);
    updatePreview();
}

void LensDialog::updatePreview() {
    if (m_previewBase.isNull()) return;
    const QVariantMap p = params();
    const QImage result = correct(m_previewBase, LensOperation::profileFor(p), LensOperation::settingsFor(p));
    const int mode = m_compare->current();
    QImage shown = (mode == 0 ? m_previewBase : result).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&shown);
    if (mode == 1) {   // 对比:左半原图、右半结果
        painter.drawImage(QRect(0, 0, shown.width() / 2, shown.height()), m_previewBase,
                          QRect(0, 0, shown.width() / 2, shown.height()));
        painter.setPen(QPen(QColor(255, 255, 255, 200), 1));
        painter.drawLine(shown.width() / 2, 0, shown.width() / 2, shown.height());
    }
    if (mode != 0) {   // 检查直线用的网格
        painter.setPen(QPen(QColor(255, 255, 255, 70), 1));
        for (int i = 1; i < 6; ++i) painter.drawLine(shown.width() * i / 6, 0, shown.width() * i / 6, shown.height());
        for (int i = 1; i < 4; ++i) painter.drawLine(0, shown.height() * i / 4, shown.width(), shown.height() * i / 4);
    }
    painter.end();
    const QSize box = m_preview->size().isEmpty() ? QSize(600, 460) : m_preview->size();
    m_preview->setPixmap(QPixmap::fromImage(shown.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    const bool any = p.value(QStringLiteral("distortion")).toBool() || p.value(QStringLiteral("tca")).toBool()
                     || p.value(QStringLiteral("vignetting")).toBool();
    m_tag->setTag(any ? qtTrId("校正开") : qtTrId("校正关"));
}

}  // namespace lens
