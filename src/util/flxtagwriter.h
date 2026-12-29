#pragma once

#include <QMap>
#include <QString>

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

/// FLXXX3, tag view of the computer: writes single texts into the tags of a music file.
///
/// Only the given fields ("title", "artist", "album", "genre", "year", "comment") change, every
/// other tag (cover, key, cues of other programs ...) and the version of the tag stay. The
/// change is made on a copy next to the file; it is read again and only takes the place of the
/// file when the new texts are in it and the length of the music is the same.
struct FlxTagResult {
    bool ok = false;
    QString error;
    QMap<QString, QString> before; // the given fields as they were in the file
};
FlxTagResult flxWriteTags(const QString& path, const QMap<QString, QString>& fields);
/// Can flxWriteTags() write into this kind of file?
bool flxTagsWritable(const QString& path);
