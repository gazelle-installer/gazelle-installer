/***************************************************************************\
 * Reverts the temporary auto-mount inhibition, even if the installer is killed.
 *
 *   Copyright (C) 2026 by the gazelle-installer authors
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 *
 * This file is part of the gazelle-installer.
\***************************************************************************/
#ifndef AUTOMOUNTGUARD_H
#define AUTOMOUNTGUARD_H

#include <QStringList>

namespace AutoMountGuard
{
    // Register what must be reverted. Call this BEFORE creating the files or masking the units,
    // so that there is no gap where being killed would leave something behind.
    // Termination and crash signals revert everything, then take their usual course.
    void arm(const QStringList &udevRules, const QStringList &mountUnits);
    // Revert everything now. Does nothing if not armed. Returns false if anything failed.
    bool release() noexcept;
}

#endif // AUTOMOUNTGUARD_H
