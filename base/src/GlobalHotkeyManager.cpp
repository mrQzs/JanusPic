#include "janus/base/GlobalHotkeyManager.h"

#include "janus/base/BasePlatformRegistry.h"
#include "janus/spi/InfraPlatformSpi.h"

#include <QMetaObject>
#include <QPointer>

namespace janus::base {

GlobalHotkeyManager::GlobalHotkeyManager(QObject* parent)
    : QObject(parent),
      m_service(BasePlatformRegistry::createGlobalHotkeyService()) {
    if (m_service) {
        QPointer<GlobalHotkeyManager> self(this);
        m_service->setCallback([self](int id) {
            if (!self) return;
            QMetaObject::invokeMethod(
                self.data(),
                [self, id]() {
                    if (self) self->handleHotkeyMessage(id);
                },
                Qt::QueuedConnection);
        });
    }
}

GlobalHotkeyManager::~GlobalHotkeyManager() = default;

bool GlobalHotkeyManager::registerHotkey(int id, quint32 vk, quint32 modifiers) {
    if (!m_service) return false;
    m_registered.remove(id);
    if (!m_service->registerHotkey(id, vk, modifiers)) {
        return false;
    }
    m_registered.insert(id, m_service->effectiveModifiers(id));
    return true;
}

void GlobalHotkeyManager::unregisterHotkey(int id) {
    if (!m_registered.contains(id)) return;
    if (m_service) {
        m_service->unregisterHotkey(id);
    }
    m_registered.remove(id);
}

quintptr GlobalHotkeyManager::messageWindowForTest() const {
    return m_service ? static_cast<quintptr>(m_service->nativeHandle()) : 0;
}

quint32 GlobalHotkeyManager::effectiveModifiersForTest(int id) const {
    if (m_service && m_registered.contains(id)) {
        return static_cast<quint32>(m_service->effectiveModifiers(id));
    }
    return m_registered.value(id, 0);
}

void GlobalHotkeyManager::handleHotkeyMessage(int id) {
    // queued 到达时可能已被注销(迟到消息):再验一次登记,防幽灵触发。
    if (m_registered.contains(id)) emit hotkeyPressed(id);
}

}  // namespace janus::base
