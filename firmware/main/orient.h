#pragma once

// Which way up the bar is, from the motion sensor's gravity reading (in g).
// Returns the screen's quarter turn: 0 standing up, side_pos_y (1 or 3) lying
// on the long edge with gravity along +y, the opposite turn for -y, or -1 when
// it can't tell (flat on the desk, face down, or held at an angle) so the
// screen stays as it is.
int orient_classify(float x, float y, float z, int side_pos_y);
