#pragma once

#include "BrowseModel.h"
#include "janus/core/XmpSidecar.h"

#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

namespace janus::ui {

class CullStore;

// 右侧信息面板：展示焦点条目的预览 + 文件区 + 评分星 + 相机/EXIF 区 + 操作按钮。
class FileInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit FileInfoPanel(QWidget* parent = nullptr);

    // B1b:评分存储(与对比选片同 key 的 CullStore,互通)。不拥有;
    // 未注入时评分行隐藏。
    void setCullStore(CullStore* store) { m_cull = store; }
    // F21 浏览器片4:只读态(归档临时路径不得进评分持久层,设计 G7)。
    void setReadOnly(bool ro) { m_readOnly = ro; }
    // 归档上下文档名(非空=归档态:补「归档」行/类型语义/「原始大小」口径;
    // 磁盘态传空)。窗口层随模式切换喂。
    void setArchiveName(const QString& name) { m_archiveName = name; }

    // 片4:收藏判定回调(设计 .info-name .star 名称旁星)。showEntry 时
    // 现查——收藏插件运行时装卸随之生效;未注入不显示。
    void setStarResolver(std::function<bool(const QString&)> resolver) {
        m_isStarred = std::move(resolver);
    }
    // F27 片4:视频元数据解析回调(旁表单一真源,设计 T4——面板不持
    // model,窗口注入 videoMetaFor;未注入视频字段仅显类型)。
    void setVideoMetaResolver(
        std::function<janus::core::VideoMeta(const QString&)> resolver) {
        m_videoMeta = std::move(resolver);
    }

    // B5-T3: XMP sidecar 元数据编辑与冲突处理回调。
    enum class ConflictDecision { Cancel, Overwrite, Reload };
    void setMetadataFallbackResolver(
        std::function<janus::core::XmpMetadata(const QString&)> resolver) {
        m_metaFallback = std::move(resolver);
    }
    void setConflictResolver(
        std::function<ConflictDecision(const QString& sidecarPath)> resolver) {
        m_conflictResolver = std::move(resolver);
    }

    void showEntry(const BrowseModel::Entry& entry);
    void clear();

signals:
    void openRequested(const QString& path);
    void editRequested(const QString& path);
    void ratingChanged(const QString& path, int rating);   // 片4:星评写入后广播
    void metadataSaved(const QString& path, const janus::core::XmpMetadata& metadata);

private:
    void rebuildStarsRow(QWidget* row, const QString& path);   // 按当前评分重绘 5 星
    void loadXmpIntoEditors(const QString& path, QLineEdit* titleEdit,
                            QPlainTextEdit* descEdit, QLineEdit* kwEdit,
                            QLabel* statusLabel);
    void saveXmpFromEditors(const QString& path, QLineEdit* titleEdit,
                            QPlainTextEdit* descEdit, QLineEdit* kwEdit,
                            QLabel* statusLabel);

    QVBoxLayout* m_body = nullptr;
    QString      m_currentPath;
    CullStore*   m_cull = nullptr;   // B1b:评分读写(可空)
    bool         m_readOnly = false; // F21 片4:归档只读(评分星禁写)
    QString      m_archiveName;      // F21 片4:归档态档名(空=磁盘)
    std::function<bool(const QString&)> m_isStarred;   // 片4:收藏判定(可空)
    std::function<janus::core::VideoMeta(const QString&)> m_videoMeta;   // F27
    std::function<janus::core::XmpMetadata(const QString&)> m_metaFallback;
    std::function<ConflictDecision(const QString&)> m_conflictResolver;
    janus::core::XmpSnapshot m_xmpSnapshot;
    int  m_loadedXmpRating = 0;
    bool m_ratingEdited = false;
};

}  // namespace janus::ui
