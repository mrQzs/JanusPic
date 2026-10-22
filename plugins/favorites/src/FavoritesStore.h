#pragma once

#include <QString>
#include <QStringList>

// P02 收藏存储：SQLite（favorites.db），以图片绝对路径 + 内容 sha1 双 key 索引。
// 文件被移动后路径失效，但内容 sha1 仍可命中（防失联）；add 命中旧 sha1 时
// 自动把记录迁移到新路径。所有操作失败安全：db 打不开时 isValid()=false，
// 各操作返回 false/空。
class FavoritesStore {
public:
    explicit FavoritesStore(const QString& dbPath);
    ~FavoritesStore();

    FavoritesStore(const FavoritesStore&) = delete;
    FavoritesStore& operator=(const FavoritesStore&) = delete;

    bool isValid() const noexcept;

    bool add(const QString& filePath);        // 幂等；旧 sha1 命中则迁移路径
    bool remove(const QString& filePath);     // 路径未命中时按内容 sha1 删
    bool contains(const QString& filePath) const;
    bool toggle(const QString& filePath);     // 返回 toggle 后是否处于收藏态

    QStringList allPaths() const;             // 按加入时间倒序
    int count() const;

    // ---- P02 收藏集(collection 列,旧库自动迁移;空串=未分组) ----
    bool setCollection(const QString& filePath, const QString& name);
    QString collectionOf(const QString& filePath) const;
    QStringList collections() const;                  // distinct 非空,字典序
    QStringList pathsInCollection(const QString& name) const;   // 空=全部

    // #EXTM3U + 每行一个绝对路径;collection 空 = 全部(B5-09 导出跟随当前收藏集)
    bool exportM3u(const QString& outPath, const QString& collection = {}) const;
    bool exportJson(const QString& outPath) const;   // {"version":1,"favorites":[...]}

private:
    QString m_connection;   // QSqlDatabase 连接名（实例唯一）
    bool    m_valid = false;
};
