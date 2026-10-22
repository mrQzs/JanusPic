#include <QCoreApplication>
#include "UrlOpenDialog.h"
#include "UrlImageFetcher.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/QuickSaver.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageIOHandler>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QFutureWatcher>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace janus::ui {

namespace {

// 字节读数:MB 一位小数,<1MB 退 KB(设计 §5「0.0 / 2.4 MB」口径)。
QString fmtBytes(qint64 bytes) {
    if (bytes < 0) return QStringLiteral("—");
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
}

}  // namespace

UrlOpenDialog::UrlOpenDialog(base::IConfigStore* cfg, QWidget* parent)
    : QDialog(parent), m_cfg(cfg) {
    m_keepDir = QStandardPaths::writableLocation(
        QStandardPaths::PicturesLocation);
    setObjectName(QStringLiteral("urlOpenDialog"));
    setModal(true);
    setWindowTitle(qtTrId("打开网络图片"));

    const int fh = fontMetrics().height();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(fh, fh, fh, fh);
    root->setSpacing(qRound(fh * 0.6));

    // ---- 头部:标题/副题(设计 3.1;系统标题栏承担关闭)。B3-14 不放 globe 徽(规则 6)----
    auto* head = new QHBoxLayout();
    head->setSpacing(qRound(fh * 0.65));
    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(qRound(fh * 0.12));
    auto* title = new QLabel(qtTrId("打开网络图片"), this);
    title->setProperty("janusRole", QStringLiteral("dialogTitle"));
    auto* sub = new QLabel(
        qtTrId("从 URL 下载并打开 · 支持 http / https · Ctrl+U"),
        this);
    sub->setProperty("janusRole", QStringLiteral("dialogTitleSub"));
    titleCol->addWidget(title);
    titleCol->addWidget(sub);
    head->addLayout(titleCol, 1);
    root->addLayout(head);

    // ---- 输入区(设计 §4)----
    // B3-14:「图片网址」小标题与下面的格式说明行不放(规则 6)——副题已写 http / https,
    // 输入框前的链接图标与占位已说明是网址;读屏名留在输入框上。

    auto* fieldRow = new QHBoxLayout();
    fieldRow->setSpacing(qRound(fh * 0.55));
    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("urlOpenInput"));
    m_input->setPlaceholderText(QStringLiteral("https://…/photo.jpg"));
    m_input->setClearButtonEnabled(true);    // 设计清空钮 → Qt 内建
    m_input->setAccessibleName(qtTrId("图片网址"));
    QFont mono = m_input->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"),
                      QStringLiteral("Consolas")});
    m_input->setFont(mono);
    // 前缀 link 图标(设计输入行前缀)。
    m_input->addAction(
        IconRepository::icon(QStringLiteral("link"),
                             palette().color(QPalette::PlaceholderText),
                             qRound(fh * 0.95)),
        QLineEdit::LeadingPosition);
    connect(m_input, &QLineEdit::textChanged, this, [this]() {
        // 设计 §12:错误/成功态下改 URL 自动回输入态(清结果卡)。
        if (m_stage != Stage::Input && m_stage != Stage::Loading)
            setStage(Stage::Input);
        revalidate();
    });
    fieldRow->addWidget(m_input, 1);
    auto* paste = new QPushButton(qtTrId("粘贴"), this);
    paste->setObjectName(QStringLiteral("urlOpenPaste"));
    paste->setToolTip(qtTrId("从剪贴板粘贴"));
    connect(paste, &QPushButton::clicked, this, [this]() {
        const QString t = QApplication::clipboard()->text().trimmed();
        if (!t.isEmpty()) m_input->setText(t);   // → textChanged → 校验
        m_input->setFocus();                     // 设计:粘贴后聚焦
    });
    fieldRow->addWidget(paste);
    root->addLayout(fieldRow);


    // ---- 最近网址(设计 §8:仅输入态,行=link 图标+完整 URL;稿未定
    // 条数/清除口,自定上限 5 + 「清除」钮,记录在案)----
    m_recentBox = new QWidget(this);
    m_recentBox->setObjectName(QStringLiteral("urlOpenRecent"));
    root->addWidget(m_recentBox);
    rebuildRecentList();

    // ---- 加载态卡(设计 §5:进度条+百分比/字节/速度读数+取消)----
    m_loadingBox = new QWidget(this);
    m_loadingBox->setObjectName(QStringLiteral("urlOpenLoading"));
    auto* lv = new QVBoxLayout(m_loadingBox);
    lv->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.7),
                           qRound(fh * 0.8), qRound(fh * 0.7));
    lv->setSpacing(qRound(fh * 0.5));
    auto* lrow = new QHBoxLayout();
    lrow->setSpacing(qRound(fh * 0.55));
    m_loadText = new QLabel(qtTrId("正在下载… 0%"), m_loadingBox);
    m_loadText->setObjectName(QStringLiteral("urlOpenLoadText"));
    m_loadText->setProperty("janusRole", QStringLiteral("rowTitle"));
    lrow->addWidget(m_loadText, 1);
    m_percent = new QLabel(m_loadingBox);
    m_percent->setObjectName(QStringLiteral("urlOpenPercent"));
    m_percent->setProperty("janusRole", QStringLiteral("rowTitle"));
    lrow->addWidget(m_percent);
    // 卡内取消钮保留供程序触发;B3-14 取消在底部「取消下载」。
    auto* cancelLoad = new QPushButton(qtTrId("取消"), m_loadingBox);
    cancelLoad->setObjectName(QStringLiteral("urlOpenCancelLoad"));
    cancelLoad->setFlat(true);
    cancelLoad->hide();
    connect(cancelLoad, &QPushButton::clicked, this, [this]() {
        emit cancelRequested();   // 宿主 abort 在飞下载
        returnToInput();
    });
    lv->addLayout(lrow);
    m_bar = new QProgressBar(m_loadingBox);
    m_bar->setObjectName(QStringLiteral("urlOpenProgress"));
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(std::max(5, qRound(fh * 0.4)));   // 设计 6px 档
    lv->addWidget(m_bar);
    auto* brow = new QHBoxLayout();
    m_bytes = new QLabel(m_loadingBox);
    m_bytes->setObjectName(QStringLiteral("urlOpenBytes"));
    m_bytes->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_speed = new QLabel(m_loadingBox);
    m_speed->setObjectName(QStringLiteral("urlOpenSpeed"));
    m_speed->setProperty("janusRole", QStringLiteral("rowDesc"));
    QFont bmono = m_bytes->font();
    bmono.setFamilies({QStringLiteral("JetBrains Mono"),
                       QStringLiteral("Consolas")});
    m_bytes->setFont(bmono);
    m_speed->setFont(bmono);
    brow->addWidget(m_bytes);
    brow->addStretch(1);
    brow->addWidget(m_speed);
    lv->addLayout(brow);
    m_bytes->hide();   // 字节 / 速度并进上面那一行(B3-14),这两枚留作读数缓存
    m_speed->hide();
    m_loadingBox->hide();
    root->addWidget(m_loadingBox);

    // ---- 成功卡(设计 §6:缩略+「下载完成」+文件名+格式/尺寸/大小)----
    m_successBox = new QWidget(this);
    m_successBox->setObjectName(QStringLiteral("urlOpenSuccess"));
    auto* sv = new QHBoxLayout(m_successBox);
    sv->setContentsMargins(qRound(fh * 0.75), qRound(fh * 0.7),
                           qRound(fh * 0.75), qRound(fh * 0.7));
    sv->setSpacing(qRound(fh * 0.7));
    m_thumb = new QLabel(m_successBox);
    m_thumb->setObjectName(QStringLiteral("urlOpenThumb"));
    const int th = qRound(fh * 4.6);   // 设计 74px @16
    m_thumb->setFixedSize(th, th);
    m_thumb->setAlignment(Qt::AlignCenter);
    sv->addWidget(m_thumb);
    auto* scol = new QVBoxLayout();
    scol->setSpacing(qRound(fh * 0.25));
    auto* okLine = new QLabel(m_successBox);
    okLine->setObjectName(QStringLiteral("urlOpenOkLine"));
    okLine->setTextFormat(Qt::RichText);
    scol->addWidget(okLine);
    m_okName = new QLabel(m_successBox);
    m_okName->setObjectName(QStringLiteral("urlOpenOkName"));
    m_okName->setProperty("janusRole", QStringLiteral("rowTitle"));
    scol->addWidget(m_okName);
    m_okMeta = new QLabel(m_successBox);
    m_okMeta->setObjectName(QStringLiteral("urlOpenOkMeta"));
    m_okMeta->setProperty("janusRole", QStringLiteral("rowDesc"));
    QFont smono = m_okMeta->font();
    smono.setFamilies({QStringLiteral("JetBrains Mono"),
                       QStringLiteral("Consolas")});
    m_okMeta->setFont(smono);
    scol->addWidget(m_okMeta);
    scol->addStretch(1);
    sv->addLayout(scol, 1);
    m_successBox->hide();
    root->addWidget(m_successBox);

    // ---- 错误卡(设计 §7:单卡三分型换装——图标/标题/正文/可选重试)----
    m_errorBox = new QWidget(this);
    m_errorBox->setObjectName(QStringLiteral("urlOpenError"));
    auto* ev = new QHBoxLayout(m_errorBox);
    ev->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.7),
                           qRound(fh * 0.8), qRound(fh * 0.7));
    ev->setSpacing(qRound(fh * 0.65));
    m_errIcon = new QLabel(m_errorBox);
    m_errIcon->setFixedSize(qRound(fh * 1.3), qRound(fh * 1.3));
    m_errIcon->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    ev->addWidget(m_errIcon, 0, Qt::AlignTop);
    auto* ecol = new QVBoxLayout();
    ecol->setSpacing(qRound(fh * 0.25));
    m_errTitle = new QLabel(m_errorBox);
    m_errTitle->setObjectName(QStringLiteral("urlOpenErrTitle"));
    m_errTitle->setTextFormat(Qt::RichText);
    ecol->addWidget(m_errTitle);
    m_errBody = new QLabel(m_errorBox);
    m_errBody->setObjectName(QStringLiteral("urlOpenErrBody"));
    m_errBody->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_errBody->setWordWrap(true);
    ecol->addWidget(m_errBody);
    m_retry = new QPushButton(qtTrId("重试"), m_errorBox);
    m_retry->setObjectName(QStringLiteral("urlOpenRetry"));
    m_retry->setFlat(true);
    m_retry->hide();   // B3-14:重试只在主按钮上,卡内不重复
    m_retry->setIcon(IconRepository::icon(
        QStringLiteral("rotate-cw"), palette().color(QPalette::Link),   // accent.ink
        qRound(fh * 0.85)));
    connect(m_retry, &QPushButton::clicked, this, [this]() {
        emit downloadRequested(url());   // err-net 卡内重试(设计 §7)
    });
    auto* rrow = new QHBoxLayout();
    rrow->addWidget(m_retry);
    rrow->addStretch(1);
    ecol->addLayout(rrow);
    ev->addLayout(ecol, 1);
    m_errorBox->hide();
    root->addWidget(m_errorBox);

    root->addStretch(1);

    // ---- 底部按钮行(设计 §10;「保留副本」片4 落位)----
    auto* foot = new QHBoxLayout();
    foot->setSpacing(qRound(fh * 0.6));
    m_keep = new QCheckBox(qtTrId("下载后保留本地副本"), this);
    m_keep->setObjectName(QStringLiteral("urlOpenKeepCopy"));   // 默认不勾(设计 §9)
    foot->addWidget(m_keep);
    foot->addStretch(1);
    m_cancel = new QPushButton(qtTrId("取消"), this);
    m_cancel->setObjectName(QStringLiteral("urlOpenCancel"));
    connect(m_cancel, &QPushButton::clicked, this, [this]() {
        if (m_loading) {   // 「取消下载」:中止下载,回到输入,不关框
            emit cancelRequested();
            returnToInput();
            return;
        }
        reject();
    });
    foot->addWidget(m_cancel);
    m_primary = new QPushButton(qtTrId("下载并打开"), this);
    m_primary->setObjectName(QStringLiteral("urlOpenPrimary"));
    m_primary->setDefault(true);             // Enter=主钮(输入框内回车)
    m_primary->setIcon(IconRepository::icon(
        QStringLiteral("download"), palette().color(QPalette::BrightText),
        qRound(fh * 0.95)));
    // 片2/片3:主钮随阶段——输入/警示态发 downloadRequested(留框进加载
    // 态);err-net=重试同径;success=「打开图片」确认关框(图已在舞台)。
    connect(m_primary, &QPushButton::clicked, this, [this]() {
        if (m_loading) return;
        if (m_stage == Stage::Success) {
            setStage(Stage::Input);
            accept();
            return;
        }
        emit downloadRequested(url());
    });
    foot->addWidget(m_primary);
    root->addLayout(foot);

    // 初始尺寸:按字体度量派生(B3-14 设计 600 宽 ≈ fh*35)。
    resize(qRound(fh * 35.0), sizeHint().height());
    revalidate();
    m_input->setFocus();
}

void UrlOpenDialog::setUrl(const QString& url) {
    m_input->setText(url.trimmed());
    m_input->setFocus();
    m_input->selectAll();
}

QString UrlOpenDialog::url() const { return m_input->text().trimmed(); }

// 阶段切换收敛点:三卡显隐 + 主钮面貌 + 校验联动。
void UrlOpenDialog::setStage(Stage s) {
    m_stage = s;
    m_loading = (s == Stage::Loading);
    m_loadingBox->setVisible(s == Stage::Loading);
    m_successBox->setVisible(s == Stage::Success);
    m_errorBox->setVisible(s == Stage::ErrNet || s == Stage::ErrType
                           || s == Stage::ErrUnsup);
    if (m_recentBox)   // 片4:最近网址仅输入态显示(设计 §8)
        m_recentBox->setVisible(s == Stage::Input
                                && !m_recentBox->findChildren<QPushButton*>()
                                        .isEmpty());
    applyPrimaryFace();
    m_input->setReadOnly(s == Stage::Loading);   // B3-14:下载中输入框只读
    if (s != Stage::ErrType) m_input->setStyleSheet(QString());
    if (m_cancel)
        m_cancel->setText(s == Stage::Loading ? qtTrId("取消下载")
                          : s == Stage::Success ? qtTrId("关闭") : qtTrId("取消"));
    revalidate();
}

// 主钮文案/图标随阶段(设计 §10):idle/warning 态=下载并打开;
// err-net=重试;success=打开图片。
void UrlOpenDialog::applyPrimaryFace() {
    const int fh = fontMetrics().height();
    QString text = qtTrId("下载并打开");
    QString iconId = QStringLiteral("download");
    if (m_stage == Stage::ErrNet || m_stage == Stage::ErrType) {   // B3-14:不是图片也给重试
        text = qtTrId("重试");
        iconId = QStringLiteral("rotate-cw");
    } else if (m_stage == Stage::Success) {
        text = qtTrId("打开图片");
        iconId = QStringLiteral("image");
    }
    m_primary->setText(text);
    m_primary->setIcon(IconRepository::icon(
        iconId, palette().color(QPalette::BrightText), qRound(fh * 0.95)));
}

void UrlOpenDialog::enterLoading() {
    m_pendingUrl = url();   // 片4:成功后记入最近网址
    m_successName.clear();  // 复核修正(中):复用不残留旧文件名
    m_startedAt.start();
    m_bar->setRange(0, 0);  // 复核修正(低):首个 total>0 前总长未知=不确定型
    m_loadText->setText(qtTrId("正在下载…"));
    m_bytes->setText(QStringLiteral("0 KB / —"));
    m_speed->setText(QStringLiteral("—"));
    if (m_percent) m_percent->clear();
    setStage(Stage::Loading);
}

void UrlOpenDialog::setProgress(qint64 receivedBytes, qint64 totalBytes) {
    if (!m_loading) return;
    if (totalBytes > 0) {
        if (m_bar->maximum() == 0) m_bar->setRange(0, 100);
        const int pct = int(std::clamp<qint64>(
            receivedBytes * 100 / totalBytes, 0, 100));
        m_bar->setValue(pct);
        if (m_percent) m_percent->setText(QStringLiteral("%1%").arg(pct));
        m_bytes->setText(QStringLiteral("%1 / %2")
                             .arg(fmtBytes(receivedBytes),
                                  fmtBytes(totalBytes)));
    } else {
        m_bar->setRange(0, 0);   // 长度未知:不确定型(设计 §13 退化口径)
        if (m_percent) m_percent->clear();
        m_bytes->setText(QStringLiteral("%1 / —").arg(fmtBytes(receivedBytes)));
    }
    const qint64 ms = m_startedAt.isValid() ? m_startedAt.elapsed() : 0;
    m_speed->setText(ms >= 200
        ? QStringLiteral("%1/s").arg(fmtBytes(receivedBytes * 1000 / ms))
        : QStringLiteral("—"));
    // B3-14:一行写全「正在下载… 1.1 MB / 2.4 MB · 820 KB/s」,百分比在右。
    m_loadText->setText(qtTrId("正在下载…") + QStringLiteral(" ") + m_bytes->text()
                        + (ms >= 200 ? QStringLiteral(" · ") + m_speed->text() : QString()));
}

// F11 片3:下载完成 → 成功卡停留(缩略/文件名/格式/尺寸/大小);图已由
// 宿主 openPath 打开,主钮「打开图片」=确认关框。
void UrlOpenDialog::showSuccess(const QString& localPath) {
    if (!m_loading) return;   // 非本框发起(粘贴路由)的下载不惊动
    const QFileInfo fi(localPath);
    QImageReader reader(localPath);
    const QSize dim = reader.size();
    const int th = m_thumb->width();
    // 确认轮修正(高):PNG 等 handler 不支持解码期缩放(setScaledSize
    // 会全解再缩)——像素量超预算(16MP≈64MB 峰值)直接跳过缩略,只显
    // 元数据;预算内且 handler 支持才预缩,否则读全图后手缩(小图无害)。
    const qint64 px =
        dim.isValid() ? qint64(dim.width()) * dim.height() : -1;
    QImage img;
    // 收官轮修正(中):预算按 8B/px 最坏口径(RGBA64,同 FrameCache)
    // ——8MP≈64MB 峰值封顶。
    if (px > 0 && px <= 8 * 1000 * 1000) {
        if (reader.supportsOption(QImageIOHandler::ScaledSize))
            reader.setScaledSize(dim.scaled(th, th, Qt::KeepAspectRatio));
        img = reader.read();
        if (!img.isNull() && (img.width() > th || img.height() > th))
            img = img.scaled(th, th, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    // 确认轮修正(中):QImageReader 认不出的注册表格式(HEIF/JXL 等嗅探
    // 放行件)与超预算大图,缩略退化为占位图标不留空白。
    m_thumb->setPixmap(!img.isNull()
        ? QPixmap::fromImage(img)
        : IconRepository::pixmap(QStringLiteral("image"),
                                 palette().color(QPalette::PlaceholderText),
                                 th / 2));
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor ok = core::tokenColor(
        plugin::ThemeToken::Success,
        dark ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light);
    if (auto* line = findChild<QLabel*>(QStringLiteral("urlOpenOkLine")))
        line->setText(qtTrId("<b style='color:%1'>下载完成</b>")
                          .arg(ok.name()));
    m_okName->setText(fi.fileName());
    m_okMeta->setText(dim.isValid()
        ? QStringLiteral("%1 · %2 × %3 · %4")
              .arg(fi.suffix().toUpper())
              .arg(dim.width())
              .arg(dim.height())
              .arg(fmtBytes(fi.size()))
        : QStringLiteral("%1 · %2")   // 注册表格式:尺寸待打开侧解码
              .arg(fi.suffix().toUpper())
              .arg(fmtBytes(fi.size())));
    m_successName = fi.fileName();
    // 片4:成功即记最近网址(去重置顶,上限 5)。
    if (!m_pendingUrl.isEmpty()) pushRecentUrl(m_pendingUrl);
    // 片4:「保留副本」——下载文件字节原样复制到图片目录(扩展名已按
    // 内容校正),命名冲突借 QuickSaver 让位;零重编码。
    if (m_keep && m_keep->isChecked() && !m_keepDir.isEmpty()) {
        // 确认轮修正(中/低):mkpath+选名+复制**全部**进 worker——GUI 不碰
        // 慢盘;选名与创建同线程消 TOCTOU(QFile::copy 不覆盖既有文件,
        // 碰撞即重选下一名,原子让位)。lambda 只捕字符串,对话框亡后
        // 线程自然收尾。
        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcherBase::finished, this,
                [this, watcher]() {
            const QString dest = watcher->result();
            watcher->deleteLater();
            if (!dest.isEmpty())
                emit copyKept(dest);
            else
                emit copyFailed(m_keepDir);
        });
        watcher->setFuture(QtConcurrent::run(
            [src = localPath, dir = m_keepDir, base = fi.completeBaseName(),
             suffix = fi.suffix()]() -> QString {
                // 测试抓真缺陷:QFile::copy 自身是 check-then-copy,并发下
                // 两 worker 可同名双成功——改 NewOnly 独占创建流拷贝
                // (fetcher TOCTOU 同款,真原子),碰撞重选下一名。
                QDir().mkpath(dir);
                QFile in(src);
                if (!in.open(QIODevice::ReadOnly)) return QString();
                for (int i = 0; i < 100; ++i) {
                    const QString dest =
                        core::QuickSaver::resolveOutputPath(dir, base, suffix);
                    if (dest.isEmpty()) return QString();
                    QFile out(dest);
                    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                        if (QFile::exists(dest)) continue;   // 碰撞:重选
                        return QString();                    // 真错误
                    }
                    // 收官轮修正(中):seek/读错(-1)/flush 全检,失败删残件
                    // ——QByteArray 版 read 分不清 EOF 与错误,用带长度口径。
                    if (!in.seek(0)) {
                        out.close();
                        QFile::remove(dest);
                        return QString();
                    }
                    QByteArray buf(1 << 20, Qt::Uninitialized);
                    bool ok = true;
                    qint64 n = 0;
                    while ((n = in.read(buf.data(), buf.size())) > 0) {
                        if (out.write(buf.constData(), n) != n) {
                            ok = false;
                            break;
                        }
                    }
                    if (n < 0 || !ok || !out.flush()) {
                        out.close();
                        QFile::remove(dest);
                        return QString();
                    }
                    out.close();
                    return dest;
                }
                return QString();   // 碰撞重试耗尽
            }));
    }
    setStage(Stage::Success);
}

void UrlOpenDialog::finishSuccess() {
    // 复核修正(中):仅加载态可走完成旁路——可见输入/错误态收到外部
    // (粘贴路由)fetched 不得误 accept 丢用户编辑。
    if (m_stage != Stage::Loading) return;
    setStage(Stage::Input);
    accept();
}

// F11 片3:三错误分型(设计 §7)。Cancelled 静默回输入态;ErrNet 卡内
// 重试+主钮变「重试」;ErrType/ErrUnsup 琥珀警示、主钮维持「下载并打开」。
void UrlOpenDialog::showFailure(int kind, const QString& error,
                                const QString& extHint) {
    if (!m_loading) return;   // 非本框发起的下载不惊动
    const auto k = UrlImageFetcher::FailKind(kind);
    if (k == UrlImageFetcher::FailKind::Cancelled) {
        returnToInput();
        return;
    }
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const auto mode = dark ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
    const int fh = fontMetrics().height();
    QString iconId;
    QColor tone;
    QString title;
    QString body;
    Stage stage = Stage::ErrNet;
    switch (k) {
        case UrlImageFetcher::FailKind::NotImage:
            stage = Stage::ErrType;
            iconId = QStringLiteral("file-off");
            tone = core::tokenColor(plugin::ThemeToken::Danger, mode);
            title = qtTrId("这不是图片文件");
            body = qtTrId("服务器返回的不是图片。请在浏览器里右键图片，选「复制图片地址」后再粘贴。");
            m_input->setStyleSheet(QStringLiteral("QLineEdit#urlOpenInput{border:1px solid %1;}")
                                       .arg(tone.name()));
            break;
        case UrlImageFetcher::FailKind::Unsupported:
            stage = Stage::ErrUnsup;
            iconId = QStringLiteral("alert");
            tone = core::tokenColor(plugin::ThemeToken::Warning, mode);
            title = qtTrId("格式不受支持");
            body = qtTrId(
                       "检测到 %1,当前未启用该解码器。可在「设置 → 插件」中"
                       "启用后重试。")
                       .arg(extHint.isEmpty()
                                ? qtTrId("未知格式")
                                : extHint.toHtmlEscaped());   // 远端可控值
            break;
        default:
            stage = Stage::ErrNet;
            iconId = QStringLiteral("x-circle");
            tone = core::tokenColor(plugin::ThemeToken::Danger, mode);
            title = error.isEmpty() ? qtTrId("下载失败")
                                    : qtTrId("下载失败：%1").arg(error.toHtmlEscaped());
            // 确认轮低:本地 IO/超限类失败首句改中性,不误导「查网络」。
            body = QStringLiteral(
                       "%1<br/><span style='font-family:JetBrains Mono,"
                       "Consolas'>%2</span>")
                       .arg(error.contains(qtTrId("过大"))
                                    || error.contains(qtTrId("临时"))
                                    || error.contains(qtTrId("写入"))
                                ? qtTrId("下载未能完成。")
                                : qtTrId("无法连接到服务器。请检查网络"
                                                 "连接或确认链接可访问。"),
                            error.toHtmlEscaped());
            break;
    }
    m_errIcon->setPixmap(
        IconRepository::pixmap(iconId, tone, qRound(fh * 1.25)));
    m_errTitle->setText(QStringLiteral("<b style='color:%1'>%2</b>")
                            .arg(tone.name(), title));
    m_errBody->setTextFormat(Qt::RichText);
    m_errBody->setText(body);
    m_retry->hide();   // B3-14:重试只在主按钮上
    setStage(stage);
}

void UrlOpenDialog::returnToInput() {
    if (m_stage == Stage::Input) return;
    setStage(Stage::Input);
    m_input->setFocus();
}

void UrlOpenDialog::reject() {
    // 设计 §12:关框(Esc/底部取消)同时取消进行中的下载。复核修正(中):
    // 成功/错误态关框也复位——重开预填同 URL 时 setText 不触发
    // textChanged,旧卡不得原样复现。
    if (m_loading) emit cancelRequested();
    if (m_stage != Stage::Input) setStage(Stage::Input);
    QDialog::reject();
}

void UrlOpenDialog::setKeepCopyDir(const QString& dir) { m_keepDir = dir; }

// 片4:最近网址行重建——标题+「清除」+每行(link 图标+mono URL 省略),
// 点击回填输入框并聚焦(不自动提交,设计 §8)。
void UrlOpenDialog::rebuildRecentList() {
    if (!m_recentBox) return;
    // 重建:清旧内容。复核修正(高):children() 返回内部列表**引用**,
    // 边删边遍历=迭代器失效——先拷贝再删。
    const QObjectList kids = m_recentBox->children();
    qDeleteAll(kids);
    // 复核修正(中):读取侧同样规范化——旧/手改配置可含任意条数/空值/
    // 重复,显示前 trim+去空+去重+截 5。
    QStringList urls =
        m_cfg ? m_cfg->get(QStringLiteral("ui/openUrl/recentUrls"))
                    .toStringList()
              : QStringList();
    for (QString& u : urls) u = u.trimmed();
    urls.removeAll(QString());
    urls.removeDuplicates();
    while (urls.size() > 5) urls.removeLast();
    if (urls.isEmpty()) {
        m_recentBox->hide();
        return;
    }
    const int fh = fontMetrics().height();
    auto* v = new QVBoxLayout(m_recentBox);
    v->setContentsMargins(0, qRound(fh * 0.3), 0, 0);
    v->setSpacing(1);
    auto* caprow = new QHBoxLayout();
    auto* cap = new QLabel(qtTrId("最近的网址"), m_recentBox);
    cap->setProperty("janusRole", QStringLiteral("rowDesc"));
    caprow->addWidget(cap);
    caprow->addStretch(1);
    auto* clearBtn = new QPushButton(qtTrId("清除"), m_recentBox);
    clearBtn->setObjectName(QStringLiteral("urlOpenRecentClear"));
    clearBtn->setFlat(true);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        if (m_cfg) {
            m_cfg->remove(QStringLiteral("ui/openUrl/recentUrls"));
            m_cfg->sync();   // 复核修正(低):与新增路径同口径,强退不复活
        }
        rebuildRecentList();
    });
    caprow->addWidget(clearBtn);
    v->addLayout(caprow);
    QFont mono = font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"),
                      QStringLiteral("Consolas")});
    for (const QString& u : urls) {
        auto* row = new QPushButton(m_recentBox);
        row->setObjectName(QStringLiteral("urlOpenRecentRow"));
        row->setFlat(true);
        row->setCursor(Qt::PointingHandCursor);
        row->setFont(mono);
        row->setText(QFontMetrics(mono).elidedText(
            u, Qt::ElideMiddle, qRound(fh * 26.0)));
        row->setProperty("janusFullUrl", u);   // 省略显示,点击用全值
        row->setStyleSheet(QString());          // 走全局样式
        connect(row, &QPushButton::clicked, this, [this, u]() {
            setUrl(u);                           // 回填+聚焦,不自动提交
        });
        v->addWidget(row);
    }
    m_recentBox->setVisible(m_stage == Stage::Input);
}

void UrlOpenDialog::pushRecentUrl(const QString& url) {
    if (!m_cfg || url.isEmpty()) return;
    // 复核修正(中):落库前剥 user-info 与 fragment(长期凭据泄露面);
    // query 保留——签名 URL(token 参数)去 query 即失效,可用性优先,
    // 记录在案。
    QUrl u(url);
    u.setUserInfo(QString());
    u.setFragment(QString());
    const QString clean = u.toString();
    QStringList urls = m_cfg->get(QStringLiteral("ui/openUrl/recentUrls"))
                           .toStringList();
    urls.removeAll(clean);      // 去重置顶
    urls.prepend(clean);
    while (urls.size() > 5) urls.removeLast();   // 上限 5(稿未定,自定)
    m_cfg->set(QStringLiteral("ui/openUrl/recentUrls"), urls);
    m_cfg->sync();
    rebuildRecentList();
}

void UrlOpenDialog::revalidate() {
    // 产品准入 looksLikeSupportedUrl 之上,对话框层再加严(片1复核中2):
    // QUrl 视 http:/image.png 为合法但 host 为空,直提交必然异步失败——
    // http/https 须有主机,file 须能落到本地路径。加载中主钮压暗(设计 §5)。
    const QUrl u(url(), QUrl::StrictMode);
    bool ok = UrlImageFetcher::looksLikeSupportedUrl(u);
    if (ok) {
        const QString scheme = u.scheme().toLower();
        if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
            ok = !u.host().isEmpty();
        else if (scheme == QLatin1String("file"))
            ok = !u.toLocalFile().isEmpty();
    }
    m_primary->setEnabled(ok && !m_loading);
}

}  // namespace janus::ui
