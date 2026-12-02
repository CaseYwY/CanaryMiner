#pragma once

namespace om {

// Presentation state for an outstanding or declined save. A confirmed save is published separately.
enum class PreferenceSaveNotice { None, NotAdmitted, Rejected, Unconfirmed };

} // namespace om
