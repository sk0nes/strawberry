/*
 * Strawberry Music Player
 * Copyright 2013-2026, Jonas Kvinge <jonas@jkvinge.net>
 *
 * Strawberry is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Strawberry is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Strawberry.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// Modified 2026-12-07: extract Japanese lyrics romanization and process handling.

#ifndef LYRICSROMANIZER_H
#define LYRICSROMANIZER_H

#include <functional>

#include <QString>

class QObject;

namespace LyricsRomanizer {

// Converts Japanese lyrics asynchronously. On failure the callback is not
// invoked, allowing the caller to retain the original lyrics. The context owns
// the process and must remain alive for the callback to run.
void Convert(QObject *context, const QString &text, std::function<void(QString)> callback);

}  // namespace LyricsRomanizer

#endif  // LYRICSROMANIZER_H
