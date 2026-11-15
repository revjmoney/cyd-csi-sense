// SPDX-License-Identifier: GPL-3.0-or-later
// CYD-CSI-SENSE by JMSCNC, Copyright (C) 2026 Rev. J. Money / JMSCNC (jmscnc.com).
// Licensed GPL-3.0-or-later; keep this attribution (GPLv3 section 7(b), see NOTICE.md).
// Buzzer / piezo / relay output on one GPIO, driven by field::ChirpPlayer from a small
// task. Config persisted in NVS ("fieldout"). Untested on hardware.
#pragma once
#include "field.h"

namespace csi {
namespace field {

void outBegin(bool isCyd);             // loads NVS, configures the pin, starts the driver task
bool outSetConfig(const OutCfg& c);    // validates (outPinProblem), applies, saves; false = rejected
OutCfg outConfig();
void outFire(AlertKind k);             // plays the pattern if the kind is in the mask
bool outBusy();
const char* outLastError();

}  // namespace field
}  // namespace csi
