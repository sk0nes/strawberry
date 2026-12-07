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

#include <utility>

#include <QtGlobal>
#include <QObject>
#include <QDebug>
#include <QByteArray>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>

#include "lyricsromanizer.h"

using namespace Qt::Literals::StringLiterals;

namespace {

constexpr int kRomanizationTimeoutMs = 5000;

QString FindPython() {
  const QString configured = qEnvironmentVariable("STRAWBERRY_ROMAJI_PYTHON");
  if (!configured.isEmpty()) return QStandardPaths::findExecutable(configured);

  const QString python3 = QStandardPaths::findExecutable(u"python3"_s);
  if (!python3.isEmpty()) return python3;
  return QStandardPaths::findExecutable(u"python"_s);
}

}  // namespace

void LyricsRomanizer::Convert(QObject *context, const QString &text, std::function<void(QString)> callback) {

  // Preserve the prototype's kana-based language detection, rather than
  // treating all Han characters (including Chinese lyrics) as Japanese.
  static const QRegularExpression japanese_pattern(u"[ぁ-ゖァ-ヺ]"_s);
  if (!context || !callback || !text.contains(japanese_pattern)) return;

  const QString python_path = FindPython();
  if (python_path.isEmpty()) {
    qWarning("Japanese romanization: Python executable not found.");
    return;
  }

  QFile resource(u":/romanization/romanizer.py"_s);
  if (!resource.open(QIODevice::ReadOnly)) {
    qWarning("Japanese romanization: embedded script could not be opened.");
    return;
  }
  const QByteArray script_data = resource.readAll();
  if (resource.error() != QFileDevice::NoError || script_data.isEmpty()) {
    qWarning("Japanese romanization: embedded script could not be read.");
    return;
  }

  QProcess *process = new QProcess(context);
  // Python needs a filesystem path, not a Qt resource URL. Keep the temporary
  // script alive until the process is destroyed and remove it automatically.
  QTemporaryFile *script = new QTemporaryFile(process);
  if (!script->open() || script->write(script_data) != script_data.size() || !script->flush()) {
    qWarning("Japanese romanization: temporary script could not be written.");
    process->deleteLater();
    return;
  }
  script->close();

  QObject::connect(process, &QProcess::started, context, [process, text]() {
    process->write(text.toUtf8());
    process->closeWriteChannel();
  });

  QObject::connect(process, &QProcess::finished, context,
                   [process, callback = std::move(callback)](int exit_code, QProcess::ExitStatus exit_status) {
    QString result = QString::fromUtf8(process->readAllStandardOutput());
    process->deleteLater();

    if (exit_status != QProcess::NormalExit || exit_code != 0 || result.trimmed().isEmpty()) {
      // Do not log input lyrics or potentially sensitive subprocess output.
      qWarning("Japanese romanization: conversion failed (exit code %d).", exit_code);
      return;
    }

    result.replace(u"\r\n"_s, u"\n"_s);
    result.replace(u'\r', u'\n');
    callback(std::move(result));
  });

  QObject::connect(process, &QProcess::errorOccurred, context, [process](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      qWarning("Japanese romanization: Python could not be started.");
      process->deleteLater();
    }
  });

  QTimer::singleShot(kRomanizationTimeoutMs, process, [process]() {
    if (process->state() != QProcess::NotRunning) {
      qWarning("Japanese romanization: conversion timed out.");
      process->kill();
    }
  });

  process->start(python_path, {u"-B"_s, u"-X"_s, u"utf8"_s, script->fileName()});

}
