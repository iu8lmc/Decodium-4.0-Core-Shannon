#pragma once

#include "Detector/PrimeMonitor.hpp"
#include <QAbstractListModel>
#include <QSortFilterProxyModel>
#include <cmath>

namespace prime_monitor {

// Only the GUI thread touches this model. DSP threads enqueue plain values
// and can revise the receipt for a slot without calling into Qt.
class HistoryModel final : public QAbstractListModel {
  struct Row {
    HistoryEntry event;
    Reception state;
  };
  std::deque<Row> rows;
  std::array<int,9> counts{};
  enum Role {
    Technology = Qt::UserRole + 1, Slot, Mode, Text, SnrDb, PreviousSnr,
    Offset, Frequency, Quality, Combined, Rx
  };

  bool duplicateSync(const HistoryEntry& entry) const {
    // Match the old PrimeSync window's 8 Hz tolerance before adding the 2× label.
    int checked=0;
    for (const auto& row : rows) {
      const auto& prev=row.event;
      if (prev.tech!=Sync) continue;
      if (++checked>64) break;
      if (prev.utc==entry.utc && prev.mode==entry.mode && prev.text==entry.text
          && std::abs(prev.hz-entry.hz)<=8) return true;
    }
    return false;
  }

public:
  explicit HistoryModel(QObject* parent=nullptr) : QAbstractListModel(parent) {}
  int countForMode(int mode) const { return counts.at(mode); }

  QHash<int,QByteArray> roleNames() const override {
    return {{Technology,"technology"}, {Slot,"slotUtc"}, {Mode,"ftMode"}, {Text,"decodedText"},
            {SnrDb,"signalDb"}, {PreviousSnr,"previousDb"}, {Offset,"offsetSec"},
            {Frequency,"audioHz"}, {Quality,"score"}, {Combined,"isCombined"}, {Rx,"rxState"}};
  }

  int rowCount(const QModelIndex& parent={}) const override {
    return parent.isValid() ? 0 : int(rows.size());
  }

  QVariant data(const QModelIndex& index, int role) const override {
    if (!index.isValid() || index.row()<0 || index.row()>=rowCount()) return {};
    const auto& row=rows[index.row()];
    const auto& e=row.event;
    switch (role) {
    case Technology: {
      static constexpr const char* names[]={"PrimeSync","PrimeSIC","PrimeLens","PrimeCooler","PrimeSNR"};
      return QString::fromLatin1(names[e.tech]);
    }
    case Slot: return QStringLiteral("%1").arg(e.utc,6,10,QLatin1Char('0')).insert(4,':').insert(2,':');
    case Mode: return e.mode;
    case Text: return QString::fromStdString(e.text);
    case SnrDb: return e.snr;
    case PreviousSnr: return e.previousSnr;
    case Offset: return e.dt;
    case Frequency: return e.hz;
    case Quality: return e.quality;
    case Combined: return e.combined;
    case Rx: return int(row.state);
    default: return {};
    }
  }

  void collect(Session& source) {
    for (auto& e : source.takeHistory()) {
      if (e.tech==Sync && duplicateSync(e)) continue;
      if (rowCount()>=historyLimit) {
        beginRemoveRows({},rowCount()-1,rowCount()-1);
        --counts[rows.back().event.mode];
        rows.pop_back();
        endRemoveRows();
      }
      const auto state=e.receipt ? e.receipt->load() : Reception::Unmatched;
      beginInsertRows({},0,0);
      ++counts[e.mode];
      rows.push_front({std::move(e),state});
      endInsertRows();
    }
    for (int i=0; i<rowCount(); ++i) {
      auto& row=rows[i];
      if (!row.event.receipt) continue;
      const auto state=row.event.receipt->load();
      if (row.state==state) continue;
      row.state=state;
      Q_EMIT dataChanged(index(i),index(i),{Rx});
    }
  }

  QSortFilterProxyModel* filtered() {
    auto* proxy=new QSortFilterProxyModel(this);
    proxy->setFilterRole(Technology);
    proxy->setSourceModel(this);
    return proxy;
  }
};
}
