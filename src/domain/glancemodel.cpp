#include "glancemodel.h"

#include <QtGlobal>
#include <QVector>

namespace GlanceModel {

namespace {

// SleepTracker::SleepStage values in `stage_timeline`.
struct Stage {
    int id;
    const char *name;
    const char *color;
};

const Stage kStages[] = {
    {2, "deep", "#3F51B5"},
    {1, "light", "#7986CB"},
    {3, "rem", "#9C27B0"},
    {0, "awake", "#F44336"},
};

const Stage *stageById(int id)
{
    for (const Stage &stage : kStages) {
        if (stage.id == id)
            return &stage;
    }
    return nullptr;
}

QVariantMap segment(const Stage &stage, double width)
{
    QVariantMap value;
    value[QStringLiteral("stage")] = QString::fromLatin1(stage.name);
    value[QStringLiteral("color")] = QString::fromLatin1(stage.color);
    value[QStringLiteral("width")] = width;
    return value;
}

QVariantList timelineSegments(const QVariantList &timeline)
{
    // Merge consecutive epochs of the same stage into one segment.
    QVector<int> runStage;
    QVector<int> runLength;
    for (const QVariant &entry : timeline) {
        const int id = entry.toMap()
            .value(QStringLiteral("stage"), -1).toInt();
        if (!stageById(id))
            continue;
        if (!runStage.isEmpty() && runStage.last() == id)
            runLength.last()++;
        else {
            runStage.append(id);
            runLength.append(1);
        }
    }
    int total = 0;
    for (int length : runLength)
        total += length;
    QVariantList result;
    if (total <= 0)
        return result;
    for (int i = 0; i < runStage.size(); ++i) {
        result.append(segment(
            *stageById(runStage.at(i)),
            double(runLength.at(i)) / total));
    }
    return result;
}

} // namespace

double progress(double value, double goal)
{
    if (value < 0.0 || goal <= 0.0)
        return -1.0;
    return qBound(0.0, value / goal, 1.0);
}

double heartRatePercentOfMax(int bpm, int maxHeartRate)
{
    if (bpm <= 0 || maxHeartRate <= 0)
        return -1.0;
    return bpm * 100.0 / maxHeartRate;
}

double hrvRatio(double rmssd, double baseline)
{
    if (rmssd <= 0.0 || baseline <= 0.0)
        return -1.0;
    return rmssd / baseline;
}

QVariantList sleepSegments(const QVariantMap &sleep)
{
    if (!sleep.value(QStringLiteral("available")).toBool())
        return QVariantList();

    const QVariantList timeline =
        sleep.value(QStringLiteral("stage_timeline")).toList();
    if (!timeline.isEmpty()) {
        const QVariantList ordered = timelineSegments(timeline);
        if (!ordered.isEmpty())
            return ordered;
    }

    const double minutes[] = {
        sleep.value(QStringLiteral("deep_minutes")).toDouble(),
        sleep.value(QStringLiteral("light_minutes")).toDouble(),
        sleep.value(QStringLiteral("rem_minutes")).toDouble(),
        sleep.value(QStringLiteral("awake_minutes")).toDouble(),
    };
    const double total =
        minutes[0] + minutes[1] + minutes[2] + minutes[3];
    QVariantList result;
    if (total <= 0.0)
        return result;
    for (int i = 0; i < 4; ++i)
        result.append(segment(kStages[i], minutes[i] / total));
    return result;
}

QString durationText(int minutes)
{
    if (minutes <= 0)
        return QStringLiteral("--");
    return QStringLiteral("%1h %2m").arg(minutes / 60).arg(minutes % 60);
}

QString distanceText(double meters)
{
    if (meters < 0.0)
        return QStringLiteral("--");
    return QStringLiteral("%1 km").arg(meters / 1000.0, 0, 'f', 2);
}

QVariantList healthItems(
    qint64 lastWorkoutStartSecs, bool sleepAvailable, int sleepMinutes)
{
    QVariantMap workout;
    workout[QStringLiteral("icon")] = QStringLiteral("ios-run");
    // An invalid QVariant cannot be marshalled over D-Bus, so omit the key.
    if (lastWorkoutStartSecs > 0)
        workout[QStringLiteral("since")] = lastWorkoutStartSecs;
    workout[QStringLiteral("value")] = QStringLiteral("--");

    QVariantMap sleep;
    sleep[QStringLiteral("icon")] = QStringLiteral("ios-moon-outline");
    sleep[QStringLiteral("value")] = sleepAvailable
        ? durationText(sleepMinutes)
        : QStringLiteral("--");

    return QVariantList() << workout << sleep;
}

} // namespace GlanceModel
