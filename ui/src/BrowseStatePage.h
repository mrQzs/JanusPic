#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

namespace janus::ui {

// B5-03/05 文件浏览里的整页状态(空文件夹 / 读不了的文件夹 / 打不开的压缩包):
// 68px 图标块、18px 标题、一行原因、等宽路径芯片、次 + 主两个按钮,居中于视图区。
class BrowseStatePage final : public QWidget {
    Q_OBJECT
public:
    explicit BrowseStatePage(QWidget* parent = nullptr);

    // warning = 图标块用警示色;body / secondaryText 可空(不显示)。
    void present(const QString& iconId, bool warning, const QString& title,
                 const QString& body, const QString& path,
                 const QString& secondaryText, const QString& primaryText);

signals:
    void secondaryTriggered();
    void primaryTriggered();

protected:
    void changeEvent(QEvent* event) override;

private:
    void retint();

    QLabel*      m_tile = nullptr;
    QLabel*      m_title = nullptr;
    QLabel*      m_body = nullptr;
    QLabel*      m_path = nullptr;
    QPushButton* m_secondary = nullptr;
    QPushButton* m_primary = nullptr;
    QString      m_iconId;
    bool         m_warning = false;
};

}  // namespace janus::ui
