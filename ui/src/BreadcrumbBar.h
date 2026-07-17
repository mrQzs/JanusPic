#pragma once

#include <QString>
#include <QWidget>

class QHBoxLayout;

namespace janus::ui {

// 面包屑路径栏：把当前目录拆成可点击的路径段，点击某段发出 navigate(累计路径)。
class BreadcrumbBar : public QWidget {
    Q_OBJECT
public:
    explicit BreadcrumbBar(QWidget* parent = nullptr);

    void    setPath(const QString& dir);
    QString path() const { return m_path; }

protected:
    void changeEvent(QEvent* e) override;   // 片2复核:字号缩放重算槽高

signals:
    void navigate(const QString& dir);

private:
    void applyMetrics();
    QHBoxLayout* m_layout = nullptr;
    QString      m_path;
};

}  // namespace janus::ui
