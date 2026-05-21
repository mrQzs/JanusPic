#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QHash>
#include <QList>
#include <QString>

#include <functional>
#include <mutex>

namespace janus::plugin {

struct JANUS_PLUGIN_API Command {
    QString               id;
    QString               title;
    QString               anchor;       // e.g. "main_menu/file/open"
    QString               shortcut;     // portable text form; UI parses via QKeySequence::fromString
    std::function<void()> trigger;
};

class JANUS_PLUGIN_API ICommandRegistry {
public:
    using ChangeHandler = std::function<void(const Command&)>;

    virtual ~ICommandRegistry() = default;

    virtual bool registerCommand(Command cmd) = 0;
    virtual bool unregisterCommand(const QString& id) = 0;
    virtual bool trigger(const QString& id) = 0;

    virtual QList<Command> all() const = 0;

    // Allow the UI layer to react when commands appear.
    virtual void onCommandRegistered(ChangeHandler h) = 0;
};

class JANUS_PLUGIN_API CommandRegistry final : public ICommandRegistry {
public:
    CommandRegistry();
    ~CommandRegistry() override;

    bool registerCommand(Command cmd) override;
    bool unregisterCommand(const QString& id) override;
    bool trigger(const QString& id) override;

    QList<Command> all() const override;
    void           onCommandRegistered(ChangeHandler h) override;

private:
    mutable std::mutex      m_mutex;
    QHash<QString, Command> m_commands;
    QList<ChangeHandler>    m_listeners;
};

}  // namespace janus::plugin
