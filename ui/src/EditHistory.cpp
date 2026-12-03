#include "EditHistory.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>
#include <utility>

namespace janus::ui {
using namespace janus::uikit;

using core::EditRecord;
using core::EditRecordStore;
using core::EditStep;

QImage EditRenderContext::run(const QVector<EditStep>& steps, int from, const QImage& input,
                              const std::atomic_bool* cancel, QList<int>* missing,
                              QVector<QImage>* outputs) const {
    QImage image = input;
    for (int i = qMax(0, from); i < steps.size(); ++i) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return {};
        if (outputs && i > qMax(0, from)) outputs->append(image);   // 上一步的输出
        const EditStep& step = steps.at(i);
        if (!step.enabled) continue;
        if (step.kind == EditStep::Kind::Raster) {
            QImage output = rasterPixels.value(step.id);
            if (output.isNull() && !storeRoot.isEmpty())
                output = EditRecordStore(storeRoot).loadBlob(record, step.rasterBlob);
            if (output.isNull()) {
                if (missing) missing->append(i);
                continue;
            }
            image = output;
            continue;
        }
        const IEditOperation* op = operations.value(step.opId);
        if (!op) {
            if (missing) missing->append(i);
            continue;
        }
        QVariantMap params = step.params;
        if (step.opVersion != op->version()) params = op->upgrade(params, step.opVersion);
        if (params.isEmpty() && !step.params.isEmpty()) {
            if (missing) missing->append(i);
            continue;
        }
        QImage next = op->apply(image, params, cancel);
        if (next.isNull()) {
            if (cancel && cancel->load(std::memory_order_relaxed)) return {};
            if (missing) missing->append(i);
            continue;
        }
        image = next;
    }
    if (outputs && qMax(0, from) < steps.size()) outputs->append(image);
    return image;
}

EditHistory::EditHistory(const QString& storeRoot, QObject* parent) : QObject(parent) {
    if (!storeRoot.isEmpty()) m_store = std::make_unique<EditRecordStore>(storeRoot);
    m_io.setMaxThreadCount(1);
    m_persistTimer.setSingleShot(true);
    m_persistTimer.setInterval(1000);   // 拖滑块连着改时合并成一次写盘
    connect(&m_persistTimer, &QTimer::timeout, this, [this] { persistNow(); });
}

EditHistory::~EditHistory() {
    flush();
}

bool EditHistory::registerOperation(IEditOperation* operation) {
    if (!operation || operation->id().isEmpty() || m_ops.contains(operation->id())) return false;
    m_ops.insert(operation->id(), operation);
    emit changed();   // 之前标成「插件未启用」的步骤现在能调了
    return true;
}

void EditHistory::unregisterOperation(const QString& id) {
    if (m_ops.remove(id)) emit changed();
}

const IEditOperation* EditHistory::operation(const QString& id) const {
    return m_ops.value(id);
}

std::optional<EditRecord> EditHistory::documentOpened(const QString& path, int page, quint64 stateId,
                                                      bool persistable) {
    persistNow(true);
    m_io.waitForDone();
    m_cache.clear();
    m_cacheOrder.clear();
    m_states.clear();
    m_rasterPixels.clear();
    m_stale = false;
    m_dirty = false;
    m_current = stateId;
    m_states.insert(stateId, {});
    m_persistable = persistable && m_store;
    m_hasStored = false;
    const QFileInfo info(path);
    m_record = {};
    m_record.path = info.absoluteFilePath();
    m_record.page = page;
    m_record.size = info.size();
    m_record.modified = info.lastModified();
    std::optional<EditRecord> found;
    if (m_persistable) {
        found = m_store->find(path, page);
        m_hasStored = found.has_value();
        if (found && !found->isEmpty()) m_record = *found;
        else {
            found.reset();
            m_stale = m_store->hasStaleRecord(path, page);
        }
    }
    emit changed();
    return found;
}

QByteArray EditHistory::prefixKey(const QVector<EditStep>& steps, int last) const {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(m_record.path.toUtf8());
    hash.addData(QByteArray::number(m_record.page));
    for (int i = 0; i <= last && i < steps.size(); ++i) {
        const EditStep& s = steps.at(i);
        // 显示文案不进指纹:只看会影响像素的东西。
        hash.addData(s.id.toRfc4122());
        hash.addData(QByteArray::number(int(s.kind)) + QByteArray::number(s.enabled ? 1 : 0)
                     + QByteArray::number(s.opVersion));
        hash.addData(s.opId.toUtf8());
        hash.addData(QJsonDocument(QJsonObject::fromVariantMap(s.params)).toJson(QJsonDocument::Compact));
    }
    return hash.result();
}

EditHistory::Start EditHistory::cachedStart(const QVector<EditStep>& steps, const QImage& original) const {
    for (int last = steps.size() - 1; last >= 0; --last) {
        const auto it = m_cache.constFind(prefixKey(steps, last));
        if (it != m_cache.constEnd()) return {last + 1, it.value()};
    }
    return {0, original};
}

void EditHistory::storeOutputs(const QVector<EditStep>& steps, int from, const QVector<QImage>& outputs) {
    for (int k = 0; k < outputs.size(); ++k) {
        const int index = from + k;
        if (index >= steps.size() || outputs.at(k).isNull()) break;
        const QByteArray key = prefixKey(steps, index);
        m_cache.insert(key, outputs.at(k));
        m_cacheOrder.removeAll(key);
        m_cacheOrder.append(key);
    }
    trimCache();
}

void EditHistory::trimCache() {
    qint64 total = 0;
    for (const QImage& image : std::as_const(m_cache)) total += image.sizeInBytes();
    while (total > m_cacheBudget && !m_cacheOrder.isEmpty()) {
        const QByteArray oldest = m_cacheOrder.takeFirst();
        total -= m_cache.value(oldest).sizeInBytes();
        m_cache.remove(oldest);
    }
}

void EditHistory::documentClosed() {
    persistNow(true);
    m_io.waitForDone();
    m_cache.clear();
    m_cacheOrder.clear();
    m_states.clear();
    m_rasterPixels.clear();
    m_current = 0;
    m_persistable = false;
    m_stale = false;
    emit changed();
}

void EditHistory::recordState(quint64 stateId, const QVector<EditStep>& steps,
                              const QHash<QUuid, QImage>& rasterOutputs) {
    m_states.insert(stateId, steps);
    for (auto it = rasterOutputs.cbegin(); it != rasterOutputs.cend(); ++it)
        m_rasterPixels.insert(it.key(), it.value());
    setCurrentState(stateId);
}

void EditHistory::setCurrentState(quint64 stateId) {
    if (!m_states.contains(stateId)) return;   // EditorSession 里不是本记录产生的状态
    m_current = stateId;
    m_dirty = true;
    schedulePersist();
    emit changed();
}

void EditHistory::resetAfterOverwrite(quint64 stateId) {
    m_persistTimer.stop();
    m_states.clear();
    m_rasterPixels.clear();
    m_states.insert(stateId, {});
    m_current = stateId;
    m_dirty = false;
    m_hasStored = false;
    if (m_store) {
        const QString path = m_record.path;
        const int page = m_record.page;
        m_io.waitForDone();
        m_store->remove(path, page);
        const QFileInfo info(path);
        m_record = {};
        m_record.path = info.absoluteFilePath();
        m_record.page = page;
    }
    emit changed();
}

void EditHistory::rebased(quint64 stateId, const QVariantMap& source, const QVector<EditStep>& steps) {
    m_record.source = source;
    m_states.clear();
    m_states.insert(stateId, steps);
    m_current = stateId;
    m_cache.clear();   // 逐步缓存是按旧底图算的
    m_cacheOrder.clear();
    m_dirty = true;
    schedulePersist();
    emit changed();
}

void EditHistory::adoptBaseState(quint64 stateId) {
    if (!currentSteps().isEmpty() || stateId == m_current) return;
    m_states.remove(m_current);
    m_states.insert(stateId, {});
    m_current = stateId;
}

EditRenderContext EditHistory::renderContext() const {
    EditRenderContext ctx;
    for (auto it = m_ops.cbegin(); it != m_ops.cend(); ++it) ctx.operations.insert(it.key(), it.value());
    ctx.rasterPixels = m_rasterPixels;
    ctx.storeRoot = m_store ? m_store->rootDir() : QString();
    ctx.record = m_record;
    return ctx;
}

void EditHistory::schedulePersist() {
    if (m_persistable) m_persistTimer.start();
}

void EditHistory::persistNow(bool closing) {
    m_persistTimer.stop();
    if (!m_persistable || (!m_dirty && !closing)) return;
    m_dirty = false;
    EditRecord record = m_record;
    record.steps = currentSteps();
    record.updated = QDateTime::currentDateTime();
    if (record.isEmpty() && !m_hasStored) return;   // 只是看过、没编辑:不建记录
    QHash<QString, QImage> blobs;
    QList<QUuid> written;
    for (EditStep& step : record.steps) {
        if (step.kind != EditStep::Kind::Raster) continue;
        if (step.rasterBlob.isEmpty()) step.rasterBlob = step.id.toString(QUuid::WithoutBraces) + QStringLiteral(".png");
        if (const QImage pixels = m_rasterPixels.value(step.id); !pixels.isNull()) {
            blobs.insert(step.rasterBlob, pixels);
            written << step.id;
        }
    }
    // 各状态里同一步的文件名保持一致,撤销后再落盘不会换名重写。
    for (auto& steps : m_states)
        for (EditStep& step : steps)
            if (step.kind == EditStep::Kind::Raster && step.rasterBlob.isEmpty())
                step.rasterBlob = step.id.toString(QUuid::WithoutBraces) + QStringLiteral(".png");
    if (record.fingerprint.isEmpty()) {
        record.fingerprint = core::fileFingerprint(record.path);
        m_record.fingerprint = record.fingerprint;
        if (record.fingerprint.isEmpty()) return;   // 原图读不了:这次不写
    }
    // 撤销掉的像素步骤重做时还要用:会话没结束前不删它们的图;关文档那次只留当前用到的。
    QSet<QString> keep;
    if (!closing)
        for (const auto& steps : std::as_const(m_states))
            for (const EditStep& step : steps)
                if (!step.rasterBlob.isEmpty()) keep << step.rasterBlob;
    EditRecordStore* store = m_store.get();
    const QPointer<EditHistory> self(this);
    const bool drop = closing && record.isEmpty();   // 关图时已经撤回原图、也没显影:整条记录删掉
    m_hasStored = !drop;
    const qint64 cap = closing ? m_capBytes : 0;
    auto future = QtConcurrent::run(&m_io, [store, record, blobs, keep, drop, cap] {
        const bool ok = drop ? store->remove(record.path, record.page) : store->save(record, blobs, keep);
        if (cap > 0) store->prune(cap);   // 关图那次顺带按上限清最旧的记录
        return ok;
    });
    // 写成功后放掉内存里的像素(之后要用就从记录目录读),EditorSession 的内存预算不被这里拖住。
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, self, watcher, written] {
        if (self && watcher->result())
            for (const QUuid& id : written) m_rasterPixels.remove(id);
        watcher->deleteLater();
    });
    watcher->setFuture(future);
}

void EditHistory::flush() {
    persistNow();
    m_io.waitForDone();
}

EditHistory::TabSnapshot EditHistory::takeTabSnapshot() {
    flush();
    TabSnapshot out;
    out.states = std::move(m_states);
    out.rasterPixels = std::move(m_rasterPixels);
    out.record = std::move(m_record);
    out.current = std::exchange(m_current, 0);
    out.persistable = std::exchange(m_persistable, false);
    out.stale = std::exchange(m_stale, false);
    out.dirty = std::exchange(m_dirty, false);
    out.hasStored = std::exchange(m_hasStored, false);
    m_cache.clear();
    m_cacheOrder.clear();
    emit changed();
    return out;
}

void EditHistory::restoreTabSnapshot(TabSnapshot snapshot) {
    persistNow(true);
    m_io.waitForDone();
    m_cache.clear();
    m_cacheOrder.clear();
    m_states = std::move(snapshot.states);
    m_rasterPixels = std::move(snapshot.rasterPixels);
    m_record = std::move(snapshot.record);
    m_current = snapshot.current;
    m_persistable = snapshot.persistable && bool(m_store);
    m_stale = snapshot.stale;
    m_dirty = snapshot.dirty;
    m_hasStored = snapshot.hasStored;
    emit changed();
}

}  // namespace janus::ui
