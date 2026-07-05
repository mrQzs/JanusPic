#pragma once

#include <QString>
#include <QVector>

namespace janus::ui {

// 片7:浏览器导航历史——back/forward 双栈(资源管理器语义)。
// visit() 记用户主动导航(树/面包屑/向上/搜索跳转):入 back 栈并清
// forward 分支;goBack/goForward 在栈间搬移,返回目标路径(不可退/进
// 时返回空串)。同址重复 visit 去重。纯数据结构,不触 UI。
class NavigationHistory {
public:
    void visit(const QString& path) {
        if (path.isEmpty() || path == m_current) return;
        if (!m_current.isEmpty()) m_back.push_back(m_current);
        if (m_back.size() > kMaxEntries)   // 上限裁最旧(长期运行不膨胀)
            m_back.removeFirst();
        m_current = path;
        m_forward.clear();   // 新导航令前进分支失效
    }

    bool canBack() const { return !m_back.isEmpty(); }
    bool canForward() const { return !m_forward.isEmpty(); }
    QString current() const { return m_current; }

    QString goBack() {
        if (m_back.isEmpty()) return {};
        m_forward.push_back(m_current);
        m_current = m_back.takeLast();
        return m_current;
    }

    QString goForward() {
        if (m_forward.isEmpty()) return {};
        m_back.push_back(m_current);
        m_current = m_forward.takeLast();
        return m_current;
    }

private:
    static constexpr int kMaxEntries = 100;   // back 栈上限
    QVector<QString> m_back;
    QVector<QString> m_forward;
    QString m_current;
};

}  // namespace janus::ui
