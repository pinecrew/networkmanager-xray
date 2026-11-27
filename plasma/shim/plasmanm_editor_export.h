/*
    SPDX-FileCopyrightText: 2026 citrux

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

/* plasma-nm generates this header at build time; it is not in its source tree.
 * For a plugin that only imports the symbols, default visibility is enough. */
#pragma once
#define PLASMANM_EDITOR_EXPORT __attribute__((visibility("default")))
