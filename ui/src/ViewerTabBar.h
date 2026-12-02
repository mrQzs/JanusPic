#pragma once

#include <QColor>
#include <QStringList>
#include <QWidget>

class QTabBar;
class QToolButton;

namespace janus::ui {

// Compact multi-tab strip hosted inside MainWindow's top toolbar area.
// Auto-hidden by MainWindow when only a single tab is open or during fullscreen.
class ViewerTabBar final : public QWidget {
    Q_OBJECT
public:
    explicit ViewerTabBar(QWidget* parent = nullptr);
    ~ViewerTabBar() override;

    void syncTabs(const QStringList& titles, const QStringList& tooltips,
                  const QStringList& filePaths, int activeIndex);
    void retintIcons(const QColor& foreground, qreal dpr);

    int tabCount() const;
    int currentIndex() const;
    QTabBar* tabBar() const noexcept { return m_tabBar; }
    QToolButton* addButton() const noexcept { return m_addButton; }

signals:
    void tabSelected(int index);
    void tabCloseRequested(int index);
    void tabMoved(int from, int to);
    void newTabRequested();
    void closeOtherTabsRequested(int index);
    void closeTabsToRightRequested(int index);
    void copyTabPathRequested(int index);

private:
    void showTabContextMenu(const QPoint& localPos);

    QTabBar*     m_tabBar = nullptr;
    QToolButton* m_addButton = nullptr;
    QStringList  m_filePaths;
};

}  // namespace janus::ui
