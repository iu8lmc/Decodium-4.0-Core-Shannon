#include "DecodiumBridge.h"
#include "DecoPortLink.h"
#include "DecolinkLink.h"
#include "flex/FlexRadioLink.h"

RemoteRadioLink* DecodiumBridge::remoteLink() const
{
    if (m_remoteIsFlex) {
        flexLinkObject();
        return m_flexLink;
    }
    if (m_remoteIsDecolink) {
        decolinkLinkObject();
        return m_decolinkLink;
    }
    decoPortLinkObject();
    return m_decoPortLink;
}

RemoteRadioLink* DecodiumBridge::remoteLinkIfAny() const
{
    if (m_remoteIsFlex)
        return m_flexLink;
    if (m_remoteIsDecolink)
        return m_decolinkLink;
    return m_decoPortLink;
}

// Decolink prende il posto della scheda audio e del CAT locali con lo stesso
// meccanismo di DecoPort: cambia solo il collegamento che sta dietro.
void DecodiumBridge::setDecolinkUseRemote(bool on)
{
    ssbStop();
    if (on) {
        if (m_decoPortUseRemote && !m_remoteIsDecolink)
            setDecoPortUseRemote(false);
        m_remoteIsFlex = false;
        m_remoteIsDecolink = true;
        setDecoPortUseRemote(true);
        if (!m_decoPortUseRemote)
            m_remoteIsDecolink = false;
    } else if (m_remoteIsDecolink) {
        setDecoPortUseRemote(false);
        m_remoteIsDecolink = false;
    }
    emit decoPortUseRemoteChanged();
}

// Il FlexRadio nativo, allo stesso modo: l'audio DAX al posto della scheda
// audio, l'API SmartSDR al posto del CAT.
QObject* DecodiumBridge::flexLinkObject() const
{
    if (!m_flexLink) {
        m_flexLink = new decodium::flex::FlexRadioLink(const_cast<DecodiumBridge*>(this));
        auto* self = const_cast<DecodiumBridge*>(this);
        // Come per DecoPort e Decolink: se la radio sparisce torna la scheda
        // audio locale, invece di decodificare silenzio.
        connect(m_flexLink, &RemoteRadioLink::linkedChanged, self, [self]() {
            if (self->m_decoPortUseRemote && self->m_remoteIsFlex
                && self->m_flexLink && !self->m_flexLink->isLinked())
                self->setFlexUseRemote(false);
        });
    }
    return m_flexLink;
}

void DecodiumBridge::setFlexUseRemote(bool on)
{
    ssbStop();
    if (on) {
        if (m_decoPortUseRemote && !m_remoteIsFlex)
            setDecoPortUseRemote(false);
        m_remoteIsDecolink = false;
        m_remoteIsFlex = true;
        setDecoPortUseRemote(true);
        if (!m_decoPortUseRemote)
            m_remoteIsFlex = false;
    } else if (m_remoteIsFlex) {
        setDecoPortUseRemote(false);
        m_remoteIsFlex = false;
    }
    emit decoPortUseRemoteChanged();
}
