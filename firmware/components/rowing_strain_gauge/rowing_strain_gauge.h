#pragma once

#include <Arduino.h>
#include "HX711.h"

namespace Rowing {

struct StrainConfig {
  // Calibration & drift thresholds (counts at Gain 64)
  float countsPerPound        = 11899.0f; // PCB-mounted neck calibration
  float driftDeadbandCounts   = 5950.0f;  // ~0.50 lbs: absorb noise & slow drift
  float maxUnloadOffsetCounts = 41650.0f; // ~3.50 lbs: max residual clamp shift to auto-zero
  float stableDeltaCounts     = 500.0f;   // ~0.04 lbs: max sample-to-sample jitter when still
  int   stableSamplesRequired = 60;       // ~0.75 s at 80 Hz before snapping offset to 0
  float driftAlpha            = 0.05f;    // EMA weight for slow drift tracking

  // Lever-arm geometry (inches from strain gauges)
  float calLeverArmIn         = (36.20f + 36.75f) * 0.5f; // 36.475 in
  float bladeStartIn          = 36.75f;
  float bladeLengthIn         = 21.375f;
  float bladeCopFraction      = 0.5f;                     // 0.5 = midpoint of blade

  float calToBladeScale() const {
    const float bladeLeverArmIn = bladeStartIn + (bladeLengthIn * bladeCopFraction);
    return calLeverArmIn / bladeLeverArmIn;
  }
};

class StrainGauge {
public:
  explicit StrainGauge(const StrainConfig& config = StrainConfig());

  void begin(int doutPin, int sckPin, uint8_t gain = 64);

  // Blocks briefly until the HX711 is ready, then tares and resets drift state
  void tare(uint8_t samples = 20);

  // Non-blocking: processes a new sample if ready. Returns true if updated.
  bool update(bool isSquared = true);

  // Force outputs
  float getForcePounds() const  { return _pounds; }
  float getForceNewtons() const { return _pounds * LBS_TO_NEWTONS; }

  // Diagnostics (for CSV / serial debugging)
  float getRawCounts() const    { return _currStrain; }
  float getZeroOffset() const   { return _zeroOffset; }
  float getNetCounts() const    { return _currStrain - _zeroOffset; }

private:
  static constexpr float LBS_TO_NEWTONS = 4.44822f;

  HX711        _amp;
  StrainConfig _cfg;
  float        _calToBladeScale = 1.0f;

  float _pounds      = 0.0f;
  float _currStrain  = 0.0f;
  float _prevStrain  = 0.0f;
  float _zeroOffset  = 0.0f;
  int   _stableCount = 0;
};

} // namespace Rowing