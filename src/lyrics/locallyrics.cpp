// SPDX-License-Identifier: GPL-3.0-or-later
#include "locallyrics.h"

#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include "utilities/lrcutils.h"
#include "utilities/textencodingutils.h"

using namespace Qt::Literals::StringLiterals;

constexpr qint64 kMaxLyricsFileSize = 1024 * 1024;

LocalLyrics LocalLyrics::Read(const QString &filename, bool synced) {
  const QFileInfo info(filename);
  if (info.suffix().compare(synced ? "lrc"_L1 : "txt"_L1, Qt::CaseInsensitive) != 0) {
    return {{}, synced ? tr("Select an LRC file (.lrc).") : tr("Select a text file (.txt).")};
  }

  QFile file(filename);
  if (!info.isFile() || !file.open(QIODevice::ReadOnly)) {
    return {{}, tr("Could not open %1 for reading.").arg(filename)};
  }

  // Use the same limit as the collection watcher, even if the file grows during the read.
  const QByteArray bytes = file.read(kMaxLyricsFileSize + 1);
  if (file.error() != QFile::NoError) {
    return {{}, tr("Could not read %1.").arg(filename)};
  }
  file.close();
  if (bytes.size() > kMaxLyricsFileSize) {
    return {{}, tr("The lyrics file is larger than 1 MiB.")};
  }

  return Validate(Utilities::TextFromData(bytes), synced);
}

LocalLyrics LocalLyrics::Validate(QString lyrics, bool synced) {
  lyrics.replace(u"\r\n"_s, u"\n"_s).replace(u'\r', u'\n');
  if (lyrics.trimmed().isEmpty()) {
    return {{}, tr("The lyrics file is empty.")};
  }
  const auto invalid_character = [](const QChar c) {
    return c == QChar::ReplacementCharacter || (c.category() == QChar::Other_Control && c != u'\n' && c != u'\t');
  };
  if (std::any_of(lyrics.cbegin(), lyrics.cend(), invalid_character)) {
    return {{}, tr("The file contains invalid text.")};
  }
  // LRC files are saved as UTF-8, which can be larger than the source encoding.
  if (synced && lyrics.toUtf8().size() > kMaxLyricsFileSize) {
    return {{}, tr("The synchronized lyrics exceed 1 MiB when encoded as UTF-8.")};
  }
  if (synced && !Utilities::ParseLRC(lyrics).has_value()) {
    return {{}, tr("Invalid LRC file. Lyric lines must start with a timestamp, for example [01:23.45].")};
  }

  return {lyrics, {}};
}
