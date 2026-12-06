#pragma once

#include <QMetaEnum>
#include <QStringList>

namespace Wizard {
Q_NAMESPACE

// Wizard order. Each identifier also supplies its lowercase --test-page name.
enum Step {
    SPLASH, TERMS, INSTALLATION, REPLACE, PARTITIONS, ENCRYPTION, CONFIRM,
    BOOT, SWAP, SERVICES, NETWORK, LOCALIZATION, USER, OLDHOME, TIPS, END
};
Q_ENUM_NS(Step)

inline QStringList pageNames()
{
    const auto steps = QMetaEnum::fromType<Step>();
    QStringList names;
    for (int i = 0; i < steps.keyCount(); ++i) {
        names.append(QString::fromLatin1(steps.key(i)).toLower());
    }
    return names;
}
}
