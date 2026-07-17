#include "UrlImageFetcher.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

namespace janus::ui {
namespace {

// 下载落地目录:系统临时区子目录,随系统清理,不污染用户图片库
// (与片F3 粘贴产物 JanusPic/pasted 同源思路)。
QString downloadDir() {
    return QDir::tempPath() + QStringLiteral("/JanusPic/downloaded");
}

// 由探测到的图像格式取扩展名(png/gif/...);jpeg→jpg 归一,空则占位。
QString extForFormat(const QByteArray& fmt) {
    const QString f = QString::fromLatin1(fmt).toLower();
    if (f.isEmpty()) return QStringLiteral("img");
    if (f == QLatin1String("jpeg")) return QStringLiteral("jpg");
    return f;
}

// F11 复核修正(高):QImageReader 认不出 ≠ 不是图片——仓内注册表有
// 自研 HEIF/AVIF/JXL/TIFF 源,openPath 能解。按魔数嗅探这些容器:
// 认出 → 放行落盘交注册表;ftyp 家族但 brand 不在支持集 → "?BRAND"
// (Unsupported 提示);其余空串(NotImage)。不依赖 URL 后缀。
QString sniffRegistryFormat(const QByteArray& d) {
    // 确认轮修正(中):ftyp 解析加 box size 边界 sanity,并扫
    // compatible_brands(仓内 HEIF 源同口径);avif 家族优先于 heif 家族
    // (mif1/msf1 是通用 MIAF,compat 含 avif 则归 avif)。魔数只判「值得
    // 交给注册表试」,不担保完整可解(下载层无从完整解码,openPath 终判)。
    if (d.size() >= 16 && d.mid(4, 4) == QByteArrayLiteral("ftyp")) {
        const quint32 boxSize =
            (quint32(quint8(d[0])) << 24) | (quint32(quint8(d[1])) << 16)
            | (quint32(quint8(d[2])) << 8) | quint32(quint8(d[3]));
        if (boxSize >= 16 && qint64(boxSize) <= d.size()) {
            // 收官轮修正(高):单遍扫描不物化列表——64MiB 恶意 ftyp 可
            // 造 1600 万个 QByteArray 撑爆内存;brand 数量封顶 64(正常
            // 文件个位数,MIAF 规范内绰绰有余)。
            static const QList<QByteArray> kAvif = {"avif", "avis"};
            static const QList<QByteArray> kHeif = {
                "heic", "heix", "hevc", "hevx", "heim", "heis",
                "hevm", "hevs",   // 收官轮修正(中):WIC 认领的序列 brand
                "heif", "mif1", "msf1"};
            const QByteArray major = d.mid(8, 4).trimmed().toLower();
            bool avifHit = kAvif.contains(major);
            bool heifHit = kHeif.contains(major);
            const int scanEnd =
                int(qMin<qint64>(boxSize, 16 + 4 * 64));   // ≤64 个 compat
            for (int off = 16; !avifHit && off + 4 <= scanEnd; off += 4) {
                const QByteArray b = d.mid(off, 4).trimmed().toLower();
                if (kAvif.contains(b)) avifHit = true;
                else if (!heifHit && kHeif.contains(b)) heifHit = true;
            }
            if (avifHit) return QStringLiteral("avif");
            if (heifHit) return QStringLiteral("heic");
            // 未知 brand:仅保留字母数字(4CC 远端可控,进富文本前无害化)。
            QString brand = QString::fromLatin1(major).toUpper();
            brand.remove(QRegularExpression(QStringLiteral("[^A-Z0-9]")));
            return QStringLiteral("?") + brand;
        }
        return {};
    }
    // JXL:容器签名 12 字节;裸流魔数规范即 FF 0A(2 字节)——加最小体积
    // 下限排除垃圾短流。TIFF 至少 header+IFD 计数。
    if (d.size() >= 12
        && d.left(12) == QByteArray::fromHex("0000000C4A584C200D0A870A"))
        return QStringLiteral("jxl");
    if (d.size() >= 32 && quint8(d[0]) == 0xFF && quint8(d[1]) == 0x0A)
        return QStringLiteral("jxl");
    if (d.size() >= 26
        && (d.left(4) == QByteArray("II\x2a\x00", 4)
            || d.left(4) == QByteArray("MM\x00\x2a", 4)))
        return QStringLiteral("tif");
    return {};
}

}  // namespace

UrlImageFetcher::UrlImageFetcher(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    // 直连:系统代理(WPAD)自动探测可分钟级阻塞首请求(UpdateChecker 同款
    // 教训,实测 file:// 也被拖入)。看图抓取是低频用户触发,代理网络失败
    // 走 failed 即可,不值当引入探测阻塞面。
    m_nam->setProxy(QNetworkProxy::NoProxy);
}

void UrlImageFetcher::setMaxBytes(qint64 maxBytes) {
    if (maxBytes > 0) m_maxBytes = maxBytes;
}

bool UrlImageFetcher::looksLikeSupportedUrl(const QUrl& url) {
    if (!url.isValid() || url.isRelative() || url.scheme().isEmpty()) return false;
    const QString s = url.scheme().toLower();
    return s == QLatin1String("http") || s == QLatin1String("https")
           || s == QLatin1String("file");
}

bool UrlImageFetcher::isBlockedRedirect(const QUrl& url) {
    const QString s = url.scheme().toLower();
    if (s != QLatin1String("http") && s != QLatin1String("https"))
        return true;   // 禁跳 file:/data: 等——重定向绝不下沉到本地/其它协议
    const QString host = url.host();
    if (host.isEmpty()) return true;
    if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0)
        return true;
    const QHostAddress addr(host);
    if (addr.isNull()) return false;   // 域名字面量:不在此解析,放行
    // isLinkLocal 覆盖 169.254/16(含云 metadata)与 fe80::/10;
    // isPrivateUse 覆盖 RFC1918 私网与 RFC4193 ULA(Qt 6.6+)。
    return addr.isLoopback() || addr.isLinkLocal() || addr.isPrivateUse();
}

void UrlImageFetcher::fetch(const QUrl& url) {
    if (m_inFlight) return;   // 在飞:忽略重复触发
    if (!looksLikeSupportedUrl(url)) {
        fail(FailKind::Network, QStringLiteral("不支持的链接：%1").arg(url.toString()));
        return;
    }

    QNetworkRequest req(url);
    req.setTransferTimeout(15000);   // 慢网兜底:15s 超时走 failed
    // 图片 CDN 常跨域跳转,需跟随;但「看似公网」的链接可能 302 到环回/内网/
    // 云 metadata(SSRF)。改用「用户校验」策略:每跳前经 isBlockedRedirect
    // 逐一放行/拦截,而非放任 NoLessSafeRedirectPolicy 只防协议降级。
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::UserVerifiedRedirectPolicy);
    // 部分站点对空 UA 返 403;给一个中性标识降低被拒概率。
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("JanusPic"));

    m_inFlight = true;
    QNetworkReply* reply = m_nam->get(req);
    m_reply = reply;   // F11 片2:cancel 句柄(QPointer,销毁自空)
    // 逐跳校验:安全目标放行(redirectAllowed),否则中止并记因(finish 取用)。
    connect(reply, &QNetworkReply::redirected, this,
            [reply](const QUrl& target) {
        if (UrlImageFetcher::isBlockedRedirect(target)) {
            reply->setProperty("janusAbortReason",
                               QStringLiteral("重定向到不安全的地址被拦截：%1")
                                   .arg(target.toString()));
            reply->abort();
        } else {
            emit reply->redirectAllowed();   // Qt6 信号公开,按文档模式放行
        }
    });
    // 边下边卡上限:超过 maxBytes 立即中止,不把超大响应全读进内存。
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, reply](qint64 received, qint64 total) {
        if ((total > 0 && total > m_maxBytes) || received > m_maxBytes) {
            reply->setProperty("janusAbortReason",
                               QStringLiteral("图片过大或下载被中止"));
            reply->abort();   // finished 里按 OperationCanceled 归为超限
            return;           // 复核修正(低):超限进度不对外转发
        }
        emit progress(received, total);   // F11 片2(additive):UI 进度转发
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply] { finish(reply); });
}

// F11 片3:统一失败出口——failed(既有签名/同步性原样)先发,分型信号
// 并发;既有消费者零感知,新 UI 只连 failedWithKind。
void UrlImageFetcher::fail(FailKind kind, const QString& error,
                           const QString& extHint) {
    QPointer<UrlImageFetcher> alive(this);   // failed 直连槽可销毁本体
    emit failed(error);
    if (!alive) return;
    emit failedWithKind(int(kind), error, extHint);
}

// F11 片2:取消在飞抓取。中止经 finished→OperationCanceledError 归因路径,
// failed 照发(信号语义不变),调用方按「已取消」文案自行降噪。
void UrlImageFetcher::cancel() {
    if (!m_inFlight || !m_reply) return;
    m_reply->setProperty("janusAbortReason", QStringLiteral("已取消"));
    m_reply->setProperty("janusCancelled", true);   // 分型判定不依赖文案
    m_reply->abort();
}

void UrlImageFetcher::finish(QNetworkReply* reply) {
    m_inFlight = false;
    m_reply.clear();
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            // 主动中止(超限/拦截重定向):用记下的原因,更清楚。
            const QString reason = reply->property("janusAbortReason").toString();
            const QString msg = reason.isEmpty()
                ? QStringLiteral("下载被中止") : reason;
            // 用户取消与安全/超限中止分型:前者 UI 静默回输入态
            // (复核修正低:属性判定,不依赖文案)。
            fail(reply->property("janusCancelled").toBool()
                     ? FailKind::Cancelled : FailKind::Network,
                 msg);
        } else {
            fail(FailKind::Network, reply->errorString());
        }
        return;
    }

    const QByteArray data = reply->readAll();
    if (data.isEmpty()) {
        fail(FailKind::Network, QStringLiteral("下载内容为空"));
        return;
    }
    if (data.size() > m_maxBytes) {   // 无 content-length 的兜底二判
        fail(FailKind::Network, QStringLiteral("图片过大（超过 %1 MB）")
                                    .arg(m_maxBytes / (1024 * 1024)));
        return;
    }

    // 用内容而非 URL 扩展名判定是否图像并取规范格式——URL 后缀常撒谎
    // (无扩展名/伪装/带 query),按 magic bytes 走最稳。
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        fail(FailKind::Network, QStringLiteral("无法读取下载内容"));
        return;
    }
    QImageReader reader(&buffer);
    const QByteArray fmt = reader.format();
    QString ext;
    if (!fmt.isEmpty() && reader.canRead()) {
        ext = extForFormat(fmt);
    } else {
        // 复核修正(高):QImageReader 拒收再按魔数嗅探仓内注册表格式
        // (HEIF/AVIF/JXL/TIFF 自研源)——认出即放行落盘交 openPath;
        // ftyp 家族未知 brand → Unsupported(按**内容**提示,不猜后缀);
        // 全不认 → NotImage。
        const QString sniffed = sniffRegistryFormat(data);
        if (sniffed.startsWith(QLatin1Char('?'))) {
            const QString brand = sniffed.mid(1);
            fail(FailKind::Unsupported,
                 QStringLiteral("检测到 %1,当前未启用该解码器").arg(brand),
                 brand);
            return;
        }
        if (sniffed.isEmpty()) {
            fail(FailKind::NotImage,
                 QStringLiteral("链接内容不是可识别的图片"));
            return;
        }
        ext = sniffed;
    }

    QDir dir(downloadDir());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        fail(FailKind::Network, QStringLiteral("无法创建临时目录：%1").arg(dir.absolutePath()));
        return;
    }

    // 文件名:优先沿用 URL 里的原名(便于识别来源),否则时间戳;扩展名
    // 一律按探测/嗅探格式校正。文件系统不安全字符剔除,空则回退时间戳。
    QString base = QFileInfo(reply->url().path()).completeBaseName().trimmed();
    base.remove(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")));
    if (base.isEmpty())
        base = QStringLiteral("下载_%1").arg(
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")));

    // 独占创建:NewOnly 在文件已存在时开失败,把「找空名」与「创建」合成
    // 一步,消除 exists()+WriteOnly 的 TOCTOU 窗口与截断风险(WriteOnly 会
    // 截断既存文件——本地同用户抢名/软链接可致覆盖)。开失败但文件不存在=
    // 真错误(权限/目录),立即失败;存在则换下一个候选名。
    QFile out;
    QString path;
    constexpr int kMaxTries = 10000;   // 兜底:防罕见死循环
    int n = 1;
    for (; n <= kMaxTries; ++n) {
        path = (n == 1)
                   ? dir.absoluteFilePath(QStringLiteral("%1.%2").arg(base, ext))
                   : dir.absoluteFilePath(
                         QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(ext));
        out.setFileName(path);
        if (out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            break;                       // 独占创建成功
        if (!out.exists()) {             // 非「已存在」的开失败:真错误
            fail(FailKind::Network, QStringLiteral("无法写入临时文件：%1").arg(path));
            return;
        }
    }
    if (n > kMaxTries) {
        fail(FailKind::Network, QStringLiteral("无法为下载生成唯一文件名"));
        return;
    }
    if (out.write(data) != data.size()) {
        out.close();
        fail(FailKind::Network, QStringLiteral("写入临时文件不完整：%1").arg(path));
        return;
    }
    out.close();
    emit fetched(path);
}

}  // namespace janus::ui
