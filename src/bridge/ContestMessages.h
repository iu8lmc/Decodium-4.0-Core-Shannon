#pragma once

#include "Detector/FtxContestMessage.hpp"

#include <QString>
#include <QStringList>

namespace decodium::decode_validation {

// What a decoded message is, as the list shows it: a doubtful one ends with "?".
inline ftx::ContestMessage contestMessage(QString const& message)
{
    std::vector<std::string> words;
    for (QString const& word : message.toUpper().simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts))
        words.push_back(word.toStdString());
    while (!words.empty() && words.back() == "?") words.pop_back();
    return ftx::contest_message(std::move(words));
}

} // namespace decodium::decode_validation
