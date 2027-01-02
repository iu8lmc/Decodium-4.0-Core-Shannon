#include "CompactDecodeKeySet.h"
#include <QMutex>
#include <QRandomGenerator>
#include <QTemporaryFile>
#include <QVector>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace {
constexpr qsizetype blockKeys = 4096;
constexpr qsizetype blockBytes = 256 * 1024;
constexpr int bucketCount = 65536;

struct Block {
    QSet<QString> keys;
    qsizetype bytes = 0;
};

struct Bucket {
    qint64 head = -1;
    quint64 mask = 0;
};

struct Record {
    qint64 previous;
    quint32 hash;
    quint32 size;
};

quint64 maskFor(quint32 hash)
{
    // The low 16 bits already select the bucket. Mix the other half
    // before picking three bits for a quick negative lookup.
    quint32 const bits = (hash >> 16) * 0x9e3779b1u;
    return (quint64(1) << ((bits >> 14) & 63))
         | (quint64(1) << ((bits >> 20) & 63))
         | (quint64(1) << (bits >> 26));
}

struct HistoryFile : QTemporaryFile {
    // Random record reads should not prefetch a whole Qt I/O buffer.
    bool openForLookup() { return open(ReadWrite | Unbuffered); }
};

// A snapshot can outlive the GUI's copy and can be the last owner on a
// worker. The file has no event handlers or thread affinity. All cursor
// operations are serialized. Records already published are immutable.
struct Store {
    HistoryFile file;
    QMutex mutex;
    size_t const seed = QRandomGenerator::global()->generate64();

    Store() { file.moveToThread(nullptr); }

    bool append(Block const& block, QVector<Bucket>& index)
    {
        QMutexLocker lock(&mutex);
        if (!file.isOpen() && !file.openForLookup()) return false;
        qint64 const start = file.size();
        if (start < 0 || !file.seek(start)) return false;

        // Publish new heads only after the entire batch was written. In
        // particular a failed write cannot damage a snapshot or lose a key.
        QVector<Bucket> next = index;
        if (next.isEmpty()) next.resize(bucketCount);
        QByteArray batch;
        batch.reserve(block.bytes + block.keys.size() * sizeof(Record));
        for (auto const& key : block.keys) {
            quint32 const hash = quint32(qHash(key, seed));
            Bucket& bucket = next[hash % bucketCount];
            auto const bytes = key.size() * sizeof(QChar);
            if (bytes > std::numeric_limits<quint32>::max()) return false;
            Record const record{bucket.head, hash, quint32(bytes)};
            bucket.head = start + batch.size();
            bucket.mask |= maskFor(hash);
            batch.append(reinterpret_cast<char const*>(&record), sizeof(record));
            batch.append(reinterpret_cast<char const*>(key.constData()), record.size);
        }
        if (file.write(batch) != batch.size() || !file.flush()) {
            file.resize(start);
            return false;
        }
        index.swap(next);
        return true;
    }

    bool contains(QVector<Bucket> const& index, QString const& key)
    {
        quint32 const hash = quint32(qHash(key, seed));
        Bucket const& bucket = index.at(hash % bucketCount);
        quint64 const mask = maskFor(hash);
        if ((bucket.mask & mask) != mask) return false;

        QMutexLocker lock(&mutex);
        qint64 pos = bucket.head;
        while (pos >= 0) {
            Record record;
            if (!file.seek(pos)
                || file.read(reinterpret_cast<char*>(&record), sizeof(record)) != sizeof(record)
                || record.previous >= pos) {
                qWarning("Decode history: cannot read temporary index");
                return false;
            }
            if (record.hash == hash && record.size == key.size() * sizeof(QChar)) {
                QByteArray const bytes = file.read(record.size);
                if (bytes.size() != record.size) {
                    qWarning("Decode history: cannot read temporary key");
                    return false;
                }
                if (!record.size || !std::memcmp(bytes.constData(), key.constData(), record.size))
                    return true;
            }
            pos = record.previous;
        }
        return false;
    }
};
} // namespace

struct CompactDecodeKeySet::Data : QSharedData {
    Block recent;
    Block previous;
    std::shared_ptr<Store> store;
    QVector<Bucket> index;
    qsizetype archived = 0;
    qsizetype retryAfter = 0;

    bool contains(QString const& key) const
    {
        return recent.keys.contains(key) || previous.keys.contains(key)
            || (archived && store->contains(index, key));
    }

    void rotate()
    {
        if (!previous.keys.isEmpty()) {
            if (!store) store = std::make_shared<Store>();
            if (!store->append(previous, index)) {
                if (!archived) store.reset();
                if (!retryAfter)
                    qWarning("Decode history: cannot write temporary file, retaining keys in memory");
                retryAfter = recent.keys.size() + blockKeys;
                return;
            }
            archived += previous.keys.size();
        }
        previous = std::exchange(recent, Block{});
        retryAfter = 0;
    }
};

CompactDecodeKeySet::CompactDecodeKeySet() = default;
CompactDecodeKeySet::~CompactDecodeKeySet() = default;
CompactDecodeKeySet::CompactDecodeKeySet(CompactDecodeKeySet const&) = default;
CompactDecodeKeySet::CompactDecodeKeySet(CompactDecodeKeySet&&) noexcept = default;
CompactDecodeKeySet& CompactDecodeKeySet::operator=(CompactDecodeKeySet const&) = default;
CompactDecodeKeySet& CompactDecodeKeySet::operator=(CompactDecodeKeySet&&) noexcept = default;

bool CompactDecodeKeySet::contains(QString const& key) const { return d && d->contains(key); }
bool CompactDecodeKeySet::isEmpty() const { return size() == 0; }
qsizetype CompactDecodeKeySet::size() const
{
    return d ? d->archived + d->previous.keys.size() + d->recent.keys.size() : 0;
}
qsizetype CompactDecodeKeySet::archivedCount() const { return d ? d->archived : 0; }
void CompactDecodeKeySet::clear() { d.reset(); }

void CompactDecodeKeySet::insert(QString const& key) { insertImpl(key, false); }

void CompactDecodeKeySet::insertImpl(QString const& key, bool sharedPair)
{
    if (!d) d = new Data;
    if (d->contains(key)) return;
    if (!sharedPair) d.detach();
    // Own the payload even for fromRawData() and avoid retaining spare capacity.
    d->recent.keys.insert(QString(key.constData(), key.size()));
    d->recent.bytes += key.size() * sizeof(QChar);
    if ((d->recent.keys.size() >= blockKeys || d->recent.bytes >= blockBytes)
        && d->recent.keys.size() >= d->retryAfter)
        d->rotate();
}

CompactDecodeKeySet& CompactDecodeKeySet::operator=(QSet<QString> const& keys)
{
    clear();
    for (auto const& key : keys) insert(key);
    return *this;
}

void CompactDecodeKeySet::insertPair(CompactDecodeKeySet& left, QString const& leftKey,
                                     CompactDecodeKeySet& right, QString const& rightKey)
{
    // One writer owns both live sets. A snapshot holds an extra reference
    // and forces a detach even if the two live keys still match.
    if (&left != &right && !leftKey.isEmpty() && leftKey == rightKey
        && left.d.constData() == right.d.constData()) {
        left.insertImpl(leftKey, left.d && left.d->ref.loadAcquire() == 2);
        right.d = left.d;
        return;
    }
    if (!leftKey.isEmpty()) left.insert(leftKey);
    if (!rightKey.isEmpty()) right.insert(rightKey);
}
