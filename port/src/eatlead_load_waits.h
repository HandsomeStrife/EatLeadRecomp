// eatlead - remove the artificial load waits (eatlead.no_min_load_time, eatlead.no_save_message_hold).
// See notes/qol-flow.md, section c.

#pragma once

namespace eatlead::load_waits {

// App::OnInit: starts watching for the script data to patch.
void Install();

}  // namespace eatlead::load_waits
