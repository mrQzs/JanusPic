#pragma once

#include "PdfBuilder.h"

#include <QDialog>
#include <QHash>
#include <QImage>
#include <QList>
#include <QStringList>
#include <QThreadPool>
#include <QVector>

class QComboBox;
class QFutureWatcherBase;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace janus::imagetopdf {

// F07 图片转 PDF 对话框（片2）：左栏可拖拽/增删/重排的缩略图清单，右栏页面
// 设置（纸张/方向/缩放/边距），底栏导出。导出时按清单当前顺序读回路径，
// 组装 PageSpec 调 buildPdf。缩略图后台异步解码（QtConcurrent + QImageReader，
// 自包含，不依赖 janus-ui）。
class ImageToPdfDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ImageToPdfDialog(const QStringList& paths,
                              QWidget* parent = nullptr);
    ~ImageToPdfDialog() override;

    // 测试直连入口。
    Q_INVOKABLE int  pageCount() const;                    // 清单当前页数
    Q_INVOKABLE void setPages(const QStringList& paths);   // 替换清单
    Q_INVOKABLE bool exportTo(const QString& pdfPath);     // 读控件→PageSpec→PDF

    QStringList orderedPaths() const;   // 按清单当前顺序的路径
    PageSpec    currentSpec() const;    // 从控件读出的页面设置

private:
    QWidget* buildListPane();
    QWidget* buildParamsPane();
    QWidget* buildFooter();

    void addPaths(const QStringList& paths);   // 去重追加
    void moveCurrent(int delta);               // 上/下移当前项
    void removeCurrent();                       // 删除当前项
    void onAddClicked();                        // 文件对话框加图
    void onExportClicked();                     // 保存对话框 + 导出
    void reloadThumbnails();                    // 补齐未缓存缩略图
    void updateSummary();

    QListWidget* m_list = nullptr;
    QComboBox*   m_paperSel = nullptr;
    QVector<QPushButton*> m_oriSeg;   // 纵向/横向/自动
    QVector<QPushButton*> m_fitSeg;   // 适应/铺满/拉伸
    QSpinBox*    m_margin = nullptr;
    QPushButton* m_exportBtn = nullptr;
    QLabel*      m_summary = nullptr;

    int m_oriIndex = 2;   // 默认自动
    int m_fitIndex = 0;   // 默认适应

    // 缩略图异步解码：每批一个独立 watcher（结果自带 path，回填不依赖可变
    // 批次快照，避免复用同一 watcher 时旧信号按新批次索引错位）。
    QThreadPool m_thumbPool;
    QList<QFutureWatcherBase*> m_thumbWatchers;
    QHash<QString, QImage> m_thumbCache;      // 已解码缩略图，按路径缓存
};

}  // namespace janus::imagetopdf
