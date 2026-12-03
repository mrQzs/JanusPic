#pragma once

#include "janus/core/EditRecord.h"
#include "janus/uikit/IEditOperation.h"

#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

#include <memory>
#include <optional>

namespace janus::ui {

// 按步骤重算要用到的东西的快照:交给工作线程,不再碰 EditHistory 本身。
struct EditRenderContext {
    QHash<QString, const uikit::IEditOperation*> operations;
    QHash<QUuid, QImage> rasterPixels;     // 内存里的像素步骤输出
    QString storeRoot;                     // 内存里没有时到记录目录读
    core::EditRecord record;

    // 从 input 开始依次应用 steps[from..]。停用的步骤跳过;像素步骤直接换成它记下的输出图;
    // 缺操作 / 读不出像素的步骤原样跳过,下标报进 missing。取消返回空图。
    // outputs(可空):收下 from 起每一步之后的图,供逐步缓存。
    QImage run(const QVector<core::EditStep>& steps, int from, const QImage& input,
               const std::atomic_bool* cancel, QList<int>* missing = nullptr,
               QVector<QImage>* outputs = nullptr) const;
};

// 一次后台重算的结果:最终图 + 各步输出(回到 GUI 线程后进逐步缓存)。
struct EditRenderResult {
    QImage image;
    int from = 0;
    QVector<QImage> outputs;
};

// B7-T4 宿主侧编辑记录(设计 docs/design/B7-T4-edit-history.md)。EditorSession 管像素和
// 撤销;这里记「每个像素状态对应哪一摞步骤」,负责落盘、重开时找回。只在 GUI 线程使用。
class EditHistory final : public QObject, public uikit::IEditOperationRegistry {
    Q_OBJECT
public:
    // storeRoot 为空 = 只记不落盘(测试默认如此)。
    explicit EditHistory(const QString& storeRoot, QObject* parent = nullptr);
    ~EditHistory() override;

    bool registerOperation(uikit::IEditOperation* operation) override;
    void unregisterOperation(const QString& id) override;
    const uikit::IEditOperation* operation(const QString& id) const;

    // 打开文档时调用;返回上次留下、可以套用的记录(没有 / 原图被改过 / 不落盘 → 空)。
    // persistable = false(压缩包里的页等临时文件):只在本次会话里记。
    std::optional<core::EditRecord> documentOpened(const QString& path, int page, quint64 stateId,
                                                   bool persistable);
    void documentClosed();
    bool staleRecord() const { return m_stale; }   // 有旧记录,但原图在外部被改过
    bool persisting() const { return m_persistable; }   // 当前文档的记录会自动落盘

    // EditorSession 新产生的状态:登记它对应的步骤,像素步骤附上输出图;并设为当前。
    void recordState(quint64 stateId, const QVector<core::EditStep>& steps,
                     const QHash<QUuid, QImage>& rasterOutputs = {});
    void setCurrentState(quint64 stateId);   // 撤销 / 重做之后
    quint64 currentState() const { return m_current; }
    QVector<core::EditStep> currentSteps() const { return m_states.value(m_current); }
    QVector<core::EditStep> stepsFor(quint64 stateId) const { return m_states.value(stateId); }
    bool knows(quint64 stateId) const { return m_states.contains(stateId); }

    // 覆盖原文件成功后:原图内容变了,旧记录作废,新内容当作新的原图。
    void resetAfterOverwrite(quint64 stateId);
    // 原图从预览升到全分辨率时 EditorSession 换了基准状态:还没有编辑,改认新状态。
    void adoptBaseState(quint64 stateId);
    // B7-T5:这张 RAW 的显影参数(空 = 没显影过,原图就是打开时解出来的图)。
    QVariantMap source() const { return m_record.source; }
    // 换了显影底图:撤销历史随会话清空,当前状态 stateId 的步骤是 steps;显影参数写进记录。
    void rebased(quint64 stateId, const QVariantMap& source, const QVector<core::EditStep>& steps);

    EditRenderContext renderContext() const;

    // 逐步缓存(设计 §7):每步输出按「原图 + 前面所有步骤」的指纹存,内存按预算淘汰最久没用的。
    // 重算时从能命中的最长前缀接着算:改第 k 步只重算 k 之后。换图时清空。
    struct Start { int from = 0; QImage input; };
    Start cachedStart(const QVector<core::EditStep>& steps, const QImage& original) const;
    void storeOutputs(const QVector<core::EditStep>& steps, int from, const QVector<QImage>& outputs);
    void setCacheBudget(qint64 bytes) { m_cacheBudget = bytes; trimCache(); }
    void flush();   // 立即把当前记录写盘并等写完(关文档 / 退出前)
    void setCapBytes(qint64 bytes) { m_capBytes = bytes; }   // 记录总量上限;关图落盘后按最近使用清理

    // Multi-tab state handoff (F45): preserves per-tab edit steps and raster pixels
    // without pruning undo blobs while the tab is backgrounded.
    struct TabSnapshot {
        QHash<quint64, QVector<core::EditStep>> states;
        QHash<QUuid, QImage> rasterPixels;
        core::EditRecord record;
        quint64 current = 0;
        bool persistable = false;
        bool stale = false;
        bool dirty = false;
        bool hasStored = false;
    };
    TabSnapshot takeTabSnapshot();
    void restoreTabSnapshot(TabSnapshot snapshot);

signals:
    void changed();   // 当前步骤变了(面板刷新)

private:
    void schedulePersist();
    void persistNow(bool closing = false);
    QByteArray prefixKey(const QVector<core::EditStep>& steps, int last) const;
    void trimCache();

    std::unique_ptr<core::EditRecordStore> m_store;
    QHash<QString, uikit::IEditOperation*> m_ops;
    QHash<quint64, QVector<core::EditStep>> m_states;
    QHash<QUuid, QImage> m_rasterPixels;   // 还没写盘的像素步骤图;写完就放掉
    core::EditRecord m_record;             // 当前文档的记录头(路径、页、大小、指纹)
    quint64 m_current = 0;
    bool m_persistable = false;
    bool m_stale = false;
    bool m_dirty = false;
    bool m_hasStored = false;
    qint64 m_capBytes = 2LL * 1024 * 1024 * 1024;              // 这张图在记录目录里已有记录(打开时找到或存过)
    QTimer m_persistTimer;
    QThreadPool m_io;                      // 一条线程:PNG 编码和写盘不卡界面、也不互相踩
    QHash<QByteArray, QImage> m_cache;     // 前缀指纹 → 这一步之后的图
    QList<QByteArray> m_cacheOrder;        // 最近用过的排在后面
    qint64 m_cacheBudget = 256LL * 1024 * 1024;
};

}  // namespace janus::ui
