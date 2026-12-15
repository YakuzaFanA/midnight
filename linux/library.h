#pragma once

class QDir;
class QString;
class View;

void LoadLibrary(View& view, const QDir& data);
bool MakeSampleLibrary(const QDir& data);
bool WriteTone(const QString& path, int seconds, double frequency = 440.0);
