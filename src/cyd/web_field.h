// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Field-test HTTP API (arm / schedule / outputs / tuning / health / events / replay / wizard).
#pragma once
class WebServer;
namespace web {
void fieldRoutes(WebServer& srv);
}
