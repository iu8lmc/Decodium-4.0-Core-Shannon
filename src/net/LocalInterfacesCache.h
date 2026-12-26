#ifndef DECODIUM_LOCAL_INTERFACES_CACHE_H
#define DECODIUM_LOCAL_INTERFACES_CACHE_H

// Interfacce di rete locali lette fuori dal thread dell'interfaccia.
//
// Su Windows QNetworkInterface::allInterfaces() e allAddresses() passano da
// GetAdaptersAddresses, che interroga il servizio Client DNS via RPC: di
// solito 4-5 ms, ma l'RPC puo' fermarsi molto di piu'. Il rotore lo chiamava
// ogni 400 ms e l'annuncio DecoPort ogni 2 s, sul thread principale: nel
// campionamento del thread principale era la voce piu' grossa dopo l'attesa
// degli eventi.
//
// Qui l'elenco si legge una volta in modo sincrono (alla prima richiesta) e
// poi si rinnova in un thread del pool quando ha piu' di kMaxAgeMs: chi chiama
// riceve subito l'ultimo elenco noto. Una scheda che cambia indirizzo si vede
// entro mezzo minuto.

#include <QElapsedTimer>
#include <QList>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkInterface>
#include <QThreadPool>

#include <utility>

namespace decodium
{
  namespace net
  {
    class LocalInterfacesCache
    {
    public:
      static constexpr qint64 kMaxAgeMs = 30000;

      static QList<QNetworkInterface> interfaces ()
      {
        return instance ().get ();
      }

      // Come QNetworkInterface::allAddresses(): gli indirizzi delle interfacce
      // nello stato IsUp.
      static QList<QHostAddress> addresses ()
      {
        QList<QHostAddress> result;
        for (QNetworkInterface const& iface : interfaces ())
          {
            if (!iface.flags ().testFlag (QNetworkInterface::IsUp))
              {
                continue;
              }
            for (QNetworkAddressEntry const& entry : iface.addressEntries ())
              {
                result.append (entry.ip ());
              }
          }
        return result;
      }

    private:
      static LocalInterfacesCache& instance ()
      {
        // Mai distrutto: un rinnovo ancora in corso all'uscita lo usa.
        static auto* cache = new LocalInterfacesCache;
        return *cache;
      }

      QList<QNetworkInterface> get ()
      {
        QMutexLocker lock {&m_mutex};
        if (!m_age.isValid ())
          {
            m_list = QNetworkInterface::allInterfaces ();
            m_age.start ();
            return m_list;
          }
        if (m_age.elapsed () >= kMaxAgeMs && !m_refreshing)
          {
            m_refreshing = true;
            QThreadPool::globalInstance ()->start ([this] {
              QList<QNetworkInterface> fresh = QNetworkInterface::allInterfaces ();
              QMutexLocker refreshLock {&m_mutex};
              m_list = std::move (fresh);
              m_age.restart ();
              m_refreshing = false;
            });
          }
        return m_list;
      }

      QMutex m_mutex;
      QList<QNetworkInterface> m_list;
      QElapsedTimer m_age;
      bool m_refreshing {false};
    };
  }
}

#endif
