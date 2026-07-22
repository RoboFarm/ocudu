// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI

#pragma once

#include "ocudu/ran/antenna_topology.h"
#include <cstddef>

namespace ocudu {
namespace ofh {

/// Open Fronthaul message type.
enum class message_type { control_plane, user_plane, num_ofh_types };

/// Maximum number of supported eAxC. Implementation defined.
constexpr unsigned MAX_NOF_SUPPORTED_EAXC = 16;

/// \brief Maximum allowed value for eAxC ID (exclusive upper bound).
///
/// Per O-RAN.WG4.CUS-Spec section 3.1.3.1.6, the eAxC ID (ecpriRtcid/ecpriPcid) is a 16-bit identifier composed of the
/// O-DU_Port_ID, BandSector_ID, CC_ID and RU_Port_ID sub-fields, whose configurable widths sum to 16 bits. Any
/// allocation permitted by the spec must therefore be supported, so the full 16-bit range [0x0000, 0xFFFF] is valid.
constexpr size_t MAX_SUPPORTED_EAXC_ID_VALUE = 65536;

/// \brief Maximum number of beamforming weights of a beam, one per O-RU TRX.
///
/// The beamforming weights are derived from the configured antenna topology, hence the number of O-RU TRXs is bounded
/// by the largest supported topology.
constexpr unsigned MAX_NOF_BEAMFORMING_WEIGHTS = get_max_nof_ports();

/// Maximum allowed value for the beam identifier, see O-RAN.WG4.CUS, 7.5.3.9.
constexpr unsigned MAX_BEAM_ID_VALUE = 32767;

} // namespace ofh
} // namespace ocudu
