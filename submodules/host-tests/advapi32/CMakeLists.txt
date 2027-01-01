#[=[
PROJECT:     LiberNT host tests
LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
PURPOSE:     Credential and inheritance host tests
COPYRIGHT:   Copyright 2026 LiberNT
]=]

host_c_test(NAME advapi32.credmatch SOURCE t_credmatch.c COMPONENT advapi32)
host_c_test(NAME ntmarta.inherit SOURCE t_inherit.c COMPONENT ntmarta)
