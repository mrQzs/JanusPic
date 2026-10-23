#pragma once

#include <QColor>
#include <QDateTime>
#include <QFrame>
#include <QImage>
#include <QSize>

class QLabel;
class QPushButton;
class QWidget;

namespace janus::ui {

// B8-04 主窗口打开压缩包:停在封面时画布右上角的书册信息卡——封面缩略、书名(卷号段
// 强调色)、文件名、页数与阅读偏好、当前页、上次读到哪,以及「从第 N 页继续」「双页阅读」。
// 设计稿的「缓存:已抽取到受管临时目录」一行不写(规则 6)。内部非导出类,仅 MainWindow 使用。
class BookInfoCard final : public QFrame {
    Q_OBJECT
public:
    struct Info {
        QString archivePath;
        int pageCount = 0;
        int currentPage = 0;        // 从 0 起
        QSize currentSize;
        QImage cover;               // 当前页(封面)解码图;卡片自己缩成缩略
        QString readingLine;        // 「右 → 左 · 封面单页」
        int lastPage = -1;          // 上次读到的跨页左页(从 0 起);< 1 = 不显示「继续」
        QString lastLabel;          // 「12–13」
        QDateTime lastWhen;
    };

    explicit BookInfoCard(QWidget* parent);

    void present(const Info& info, const QColor& accentInk);
    void dismiss();
    int continuePage() const { return m_continuePage; }

signals:
    void continueRequested(int page);
    void readRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QLabel* m_thumb = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_file = nullptr;
    QLabel* m_meta = nullptr;
    QLabel* m_reading = nullptr;
    QLabel* m_current = nullptr;
    QLabel* m_lastKey = nullptr;
    QLabel* m_last = nullptr;
    QPushButton* m_continue = nullptr;
    QPushButton* m_read = nullptr;
    qint64 m_coverKey = 0;
    qreal m_coverDpr = 0;
    int m_continuePage = -1;
};

}  // namespace janus::ui
