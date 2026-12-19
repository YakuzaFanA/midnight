#pragma once
#include "bassio.h"
#include <QProcess>
#include <QRegularExpression>
#include <QStringList>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <thread>
#include <sys/prctl.h>
#include <signal.h>

// Untagged songs use the existing FFmpeg installation for integrated loudness and sample peak.
class Levels {
    loudness::Cache cache;
    std::mutex mutex;
    std::condition_variable changed;
    QStringList library, priority;
    QString working;
    std::atomic<bool> stopping{false}, cancel{false};
    std::jthread worker;

    void Measure(const QString& path)
    {
        const auto file = path.toStdString();
        double db, peak;
        if (cache.Find(file, db, peak) || bassio::Tagged(file))
            return;
        QProcess meter;
        meter.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGKILL); });
        meter.start("ffmpeg", {"-hide_banner", "-nostats", "-nostdin", "-i", path, "-vn", "-af",
                               "ebur128=peak=sample:framelog=verbose", "-f", "null", "-"});
        while (!meter.waitForFinished(100)) {
            if (meter.state() == QProcess::NotRunning)
                return;
            if (stopping || cancel) {
                meter.kill();
                meter.waitForFinished();
                return;
            }
        }
        if (meter.exitCode() != 0)
            return;
        static const QRegularExpression summary(R"(I:\s+(-?[\d.]+) LUFS.*Peak:\s+(-?[\d.]+) dBFS)",
                                                QRegularExpression::DotMatchesEverythingOption);
        const QString report = QString::fromUtf8(meter.readAllStandardError());
        const auto result = summary.match(report.mid(std::max<qsizetype>(0, report.lastIndexOf("Summary:"))));
        if (!result.hasMatch())
            return;
        db = result.captured(1).toDouble();
        peak = std::pow(10., result.captured(2).toDouble() / 20);
        if (db > -70 && peak > 0) {
            cache.Add(file, db, peak);
            ++version;
        }
    }

    void Run()
    {
        std::unique_lock lock(mutex);
        for (;;) {
            changed.wait(lock, [this] { return stopping || !priority.empty() || !library.empty(); });
            if (stopping)
                return;
            cancel = false;
            working = !priority.empty() ? priority.takeFirst() : library.takeFirst();
            lock.unlock();
            Measure(working);
            lock.lock();
            working.clear();
            busy = !library.empty() || !priority.empty();
        }
    }

public:
    std::atomic<unsigned> version{0};
    std::atomic<bool> busy{false};

    void Open(const QString& file) { cache.Open(file.toStdString()); }
    ~Levels() { Stop(); }
    void Stop()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        changed.notify_one();
        if (worker.joinable())
            worker.join();
    }

    void Schedule(QStringList files, bool urgent)
    {
        std::lock_guard lock(mutex);
        if (urgent) {
            for (const auto& file : files)
                if (!file.isEmpty() && file != working && !priority.contains(file))
                    priority.append(file);
        } else {
            library = std::move(files);
            if (library.empty()) {
                cancel = true;
                priority.clear();
            }
        }
        busy = !library.empty() || !priority.empty() || !working.isEmpty();
        if (busy && !worker.joinable())
            worker = std::jthread([this] { Run(); });
        changed.notify_one();
    }

    static double Gain(double db, double peak)
    {
        return std::min(std::pow(10., db / 20), peak > 0 ? 1. / peak : 1.);
    }

    bool Lookup(const QString& path, double& gain)
    {
        double lufs, peak;
        if (!cache.Find(path.toStdString(), lufs, peak) || !std::isfinite(lufs) || !std::isfinite(peak))
            return false;
        gain = Gain(-17.25 - lufs, peak);
        return true;
    }
};
