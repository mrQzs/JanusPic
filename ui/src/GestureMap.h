#pragma once

#include <QPair>
#include <QString>
#include <QVector>

namespace janus::base { class IConfigStore; }

namespace janus::ui {

// F35 片2:手势映射持久层(设计 T5)。纯数据,动作派发在 MainWindow(片5)。
//
// 存储:`ui/gestures/mappings` = QStringList,条目 "SEQ=action"(按**首个**
// `=` 切分,两端非空)。载入全量校验:序列 ∈UDLR/1–6/相邻不重复
// (GestureRecognizer::isValidSequence),动作 ∈ GestureActions 目录,重复
// 序列到先得——坏条目静默丢弃(损坏配置不放大)。
//
// 首次运行判定不看 mappings 键(QSettings 系后端对空 QStringList 读回有
// 歧义):`ui/gestures/initialized`(bool)缺 → 首次(写默认 7 条+置真);
// 在 → 尊重现列表(含用户删光的空表)。
class GestureMap {
public:
    explicit GestureMap(janus::base::IConfigStore* config);   // 构造即 reload

    void reload();
    QString actionFor(const QString& seq) const;              // 未映射返空
    QVector<QPair<QString, QString>> entries() const { return m_entries; }
    void set(const QString& seq, const QString& actionId);    // 覆盖同序列
    void remove(const QString& seq);
    void resetToDefaults();
    static QVector<QPair<QString, QString>> defaults();       // 设计稿 7 条

private:
    void persist();

    janus::base::IConfigStore* m_config = nullptr;
    QVector<QPair<QString, QString>> m_entries;   // 有序(呈现序)
};

}  // namespace janus::ui
