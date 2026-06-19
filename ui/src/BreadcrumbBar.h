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

signals:
    void navigate(const QString& dir);

private:
    QHBoxLayout* m_layout = nullptr;
    QString      m_path;
};

}  // namespace janus::ui
