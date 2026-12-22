#pragma once

#include <QObject>

class LetheQmlSmokeTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void loadsMainAndAllPagesWithZeroWarnings();
};
