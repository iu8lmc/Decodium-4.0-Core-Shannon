// Interfacce di rete dalla cache (src/net/LocalInterfacesCache.h): lo stesso
// elenco di QNetworkInterface, senza rileggerlo a ogni chiamata.
#include "src/net/LocalInterfacesCache.h"

#include <QElapsedTimer>
#include <QSet>
#include <QtTest>

class TestLocalInterfacesCache : public QObject
{
  Q_OBJECT

private:
  static QStringList names (QList<QNetworkInterface> const& list)
  {
    QStringList result;
    for (QNetworkInterface const& iface : list)
      {
        result << iface.name ();
      }
    result.sort ();
    return result;
  }

private slots:
  void sameInterfacesAsQt ()
  {
    QCOMPARE (names (decodium::net::LocalInterfacesCache::interfaces ()),
              names (QNetworkInterface::allInterfaces ()));
  }

  void sameAddressesAsQt ()
  {
    QSet<QString> cached;
    for (QHostAddress const& address : decodium::net::LocalInterfacesCache::addresses ())
      {
        cached.insert (address.toString ());
      }
    QSet<QString> direct;
    for (QHostAddress const& address : QNetworkInterface::allAddresses ())
      {
        direct.insert (address.toString ());
      }
    QCOMPARE (cached, direct);
  }

  void repeatedCallsDoNotEnumerateAgain ()
  {
    decodium::net::LocalInterfacesCache::interfaces ();
    QElapsedTimer timer;
    timer.start ();
    for (int i = 0; i < 2000; ++i)
      {
        decodium::net::LocalInterfacesCache::addresses ();
      }
    // Una enumerazione vera costa ~4 ms: 2000 sarebbero secondi.
    QVERIFY2 (timer.elapsed () < 500, qPrintable (QString::number (timer.elapsed ())));
  }
};

QTEST_GUILESS_MAIN (TestLocalInterfacesCache)
#include "test_local_interfaces_cache.moc"
