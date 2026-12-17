/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file seaPatchFFT.I
 */

/**
 * Returns the wind speed in metres per second.
 */
INLINE float SeaPatchFFT::
get_wind_speed() const {
  return _wind_speed;
}

/**
 * Returns the heading, in degrees, of the direction the wind blows towards.
 */
INLINE float SeaPatchFFT::
get_wind_heading() const {
  return _wind_heading;
}

/**
 * Returns the significant wave height in metres.
 */
INLINE float SeaPatchFFT::
get_wave_height() const {
  return _wave_height;
}

/**
 * Returns the factor of the sideways displacement that sharpens the crests.
 */
INLINE float SeaPatchFFT::
get_choppiness() const {
  return _choppiness;
}

/**
 * Returns the resolution of each cascade's FFT.
 */
INLINE int SeaPatchFFT::
get_size() const {
  return _size;
}

/**
 * Returns the number of cascades.
 */
INLINE int SeaPatchFFT::
get_num_cascades() const {
  return _num_cascades;
}

/**
 * Returns the size, in metres, of the tile that the indicated cascade
 * repeats over.
 */
INLINE float SeaPatchFFT::
get_tile_size(int cascade) const {
  nassertr(cascade >= 0 && cascade < _num_cascades, 1.0f);
  return _tiles[cascade];
}

/**
 * Returns true if setup() succeeded, so that the textures are being computed.
 */
INLINE bool SeaPatchFFT::
is_ready() const {
  return _buffer != nullptr;
}
