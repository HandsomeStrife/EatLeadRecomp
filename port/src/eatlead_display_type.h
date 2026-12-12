// eatlead - the Display type row's live apply (eatlead_display_type_logic.h). See notes/brightness.md.

#pragma once

namespace eatlead::display_type {

// App::OnInit: watch kernel.display_gamma_type on the game thread.
void Install();

}  // namespace eatlead::display_type
