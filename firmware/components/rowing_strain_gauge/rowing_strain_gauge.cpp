#include "rowing_strain_gauge.h"
#include <math.h>

namespace Rowing {

StrainGauge::StrainGauge(const StrainConfig& config)
  : _cfg(config),
    _calToBladeScale(config.calToBladeScale()) {}

void StrainGauge::begin(int doutPin, int sckPin, uint8_t gain) {
  _amp.begin(doutPin, sckPin, gain);
}

void StrainGauge::tare(uint8_t samples) {
  while (!_amp.is_ready()) {
    delay(10);
  }
  _amp.tare(samples);
  _zeroOffset  = 0.0f;
  _prevStrain  = 0.0f;
  _currStrain  = 0.0f;
  _pounds      = 0.0f;
  _stableCount = 0;
}

bool StrainGauge::update(bool isSquared) {
  if (!_amp.is_ready()) {
    return false;
  }

  _currStrain = _amp.get_value(1);
  const float netCounts = _currStrain - _zeroOffset;

  // Track whether the oar is physically still or still bouncing/swinging
  if (fabsf(_currStrain - _prevStrain) < _cfg.stableDeltaCounts) {
    _stableCount++;
  } else {
    _stableCount = 0;
  }

  // 1. Inside deadband: absorb slow drift and output exact 0.00 lbs
  if (fabsf(netCounts) < _cfg.driftDeadbandCounts) {
    _zeroOffset = (1.0f - _cfg.driftAlpha) * _zeroOffset + _cfg.driftAlpha * _currStrain;
    _pounds = 0.0f;
  }
  // 2. Post-unload clamp offset that has settled still: snap to 0
  else if (fabsf(netCounts) < _cfg.maxUnloadOffsetCounts &&
           _stableCount >= _cfg.stableSamplesRequired) {
    _zeroOffset = _currStrain;
    _pounds = 0.0f;
    _stableCount = 0;
  }
  // 3. Active load: freeze zero offset and compute equivalent blade force
  else if (isSquared) {
    const float calPounds = netCounts / _cfg.countsPerPound;
    _pounds = calPounds * _calToBladeScale;
  }
  // 4. Blade is feathered
  else {
    _pounds = 0.0f;
  }

  _prevStrain = _currStrain;
  return true;
}

} // namespace Rowing