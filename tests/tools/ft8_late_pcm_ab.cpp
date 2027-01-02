// Validate the real FT8 window/seek math without audio devices or CAT.
#include "src/bridge/PttTransitionPolicy.h"
#include <QBuffer>
#include <QByteArray>
#include <QtGlobal>
#include <cassert>
#include <iostream>

int main()
{
    using decodium::tx::LegacyFrameWindow;
    constexpr qint64 slot = 30000;
    auto const w = LegacyFrameWindow::forAlignedFrame(slot+20,15000,500,12640);
    assert(w.alignedFt8 && w.deadlineMs==13140);
    for (int rate : {48000, 192000}) {
        constexpr int bytesPerFrame=4;
        qint64 const waveformFrames=qint64(rate)*12640/1000;
        QByteArray wave(int(waveformFrames*bytesPerFrame), '\0');
        for (int i=0;i<wave.size();++i) wave[i]=char((i*37+11)%251);
        for (int preparedAt : {0, 1000, 3000}) {
            int const silence=qMax(0,500-preparedAt);
            QByteArray pcm(int(qint64(rate)*silence/1000*bytesPerFrame),'\0');
            pcm.append(wave);
            for (int firstWrite : {500, 650, 1120, 2000, 3000, 7500, 13139, 13140, 15000}) {
                if(firstWrite<preparedAt)continue;
                QBuffer input(&pcm);assert(input.open(QIODevice::ReadOnly));
                if(!w.allows(slot+firstWrite))continue;
                int const skipped=w.alignedSkipMs(slot+firstWrite,500,silence);
                qint64 const skipFrames=qint64(rate)*skipped/1000;
                qint64 const skipBytes=skipFrames*bytesPerFrame;
                assert(skipBytes<pcm.size() && input.seek(skipBytes));
                qint64 const expectedFrames=qint64(rate)*qMax(0,firstWrite-500)/1000;
                qint64 const expectedOffset=expectedFrames*bytesPerFrame;
                assert(input.readAll()==wave.mid(int(expectedOffset)));
                qint64 const planMs=12640+silence;
                qint64 const remainMs=qMax<qint64>(1,planMs-skipped);
                assert(firstWrite+remainMs==13140);
                assert(firstWrite+w.remainingMs(slot+firstWrite,w.releaseTailMs)==13440);
                assert(firstWrite+w.remainingMs(slot+firstWrite,w.pttTailMs)==13490);
            }
        }
        assert(!w.allows(slot+13140));
        assert(!w.allows(slot+15000));
    }
    std::cout << "PASS FT8 waveform slices and slot-bounded timers for 48/192 kHz, including +2 and +3 seconds\n";
}
