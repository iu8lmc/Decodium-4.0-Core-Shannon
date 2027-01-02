#ifndef DECODIUM_ICOM_STARTUP_READ_HPP
#define DECODIUM_ICOM_STARTUP_READ_HPP

#include <QByteArray>
#include <QElapsedTimer>
#include <hamlib/rig.h>

namespace decodium::cat {

// Used on the CAT worker only. A CI-V read can lose its first two replies
// while an interface settles. Give the backend one additional transaction,
// never a second rig_get_freq(): Hamlib can cache a failed read's old dial.
class IcomStartupRead
{
public:
    void prepare(char const* timeout, char const* retry, char const* timeoutRetry)
    {
        stop();
        timeout_ = timeout;
        // Respect non-standard timing from hamlib_settings.json.
        if (timeout_ == "700" && QByteArray(retry) == "1" && QByteArray(timeoutRetry) == "0")
            clock_.start();
    }

    int restoreTimeout(RIG* rig) const
    {
        // Hamlib 4.7.0 rig_open restores the model timeout over the value
        // supplied before open. This token is local and sends no CAT command.
        if (timeout_.isEmpty())
            return RIG_OK;
        return rig_set_conf(rig, rig_token_lookup(rig, "timeout"), timeout_.constData());
    }

    void stop() { clock_.invalidate(); }

    // Include the first normal 2 s poll, since the initial synchronous
    // frequency query can be answered entirely from Hamlib's cache.
    bool active() const { return clock_.isValid() && clock_.elapsed() < 2800; }

    template<typename Read>
    int read(RIG* rig, Read const& operation) const
    {
        if (!active())
            return operation();
        auto const retry = rig_token_lookup(rig, "retry");
        if (retry == RIG_CONF_END || rig_set_conf(rig, retry, "2") != RIG_OK)
            return operation();

        // Only a Hamlib getter goes here. Restore before the caller can
        // throw on an error, issue a write, or process a queued PTT event.
        int const rc = operation();
        int const restored = rig_set_conf(rig, retry, "1");
        return restored == RIG_OK ? rc : restored;
    }

private:
    QByteArray timeout_;
    QElapsedTimer clock_;
};

} // namespace decodium::cat

#endif
