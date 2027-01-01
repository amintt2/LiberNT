#[=[
PROJECT:     LiberNT host tests
LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
PURPOSE:     Windows Event Log API host tests
COPYRIGHT:   Copyright 2026 LiberNT
]=]

host_c_test(NAME wevtapi.session SOURCE t_session.c COMPONENT wevtapi DEFINES WIN32_LEAN_AND_MEAN)
host_c_test(NAME wevtapi.subscription SOURCE t_subscription.c COMPONENT wevtapi DEFINES WIN32_LEAN_AND_MEAN)
