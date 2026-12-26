#pragma once

#include <QSet>
#include <QSharedData>
#include <QString>

// An exact, session-local set. Snapshots can be read on a worker while the
// owner appends entries. Old keys spill to an indexed temporary file.
class CompactDecodeKeySet
{
public:
    CompactDecodeKeySet();
    ~CompactDecodeKeySet();
    CompactDecodeKeySet(CompactDecodeKeySet const&);
    CompactDecodeKeySet(CompactDecodeKeySet&&) noexcept;
    CompactDecodeKeySet& operator=(CompactDecodeKeySet const&);
    CompactDecodeKeySet& operator=(CompactDecodeKeySet&&) noexcept;
    CompactDecodeKeySet& operator=(QSet<QString> const& keys);

    void insert(QString const& key);
    bool contains(QString const& key) const;
    bool isEmpty() const;
    qsizetype size() const;
    void clear();

    static void insertPair(CompactDecodeKeySet& left, QString const& leftKey,
                           CompactDecodeKeySet& right, QString const& rightKey);

private:
    friend class TestCompactDecodeKeySet;
    qsizetype archivedCount() const;
    void insertImpl(QString const& key, bool sharedPair);
    struct Data;
    QExplicitlySharedDataPointer<Data> d;
};
