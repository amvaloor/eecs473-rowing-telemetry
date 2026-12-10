#include "rowing_imu.h"
#include <cmath>

namespace Rowing {

    IMU::IMU(int SDA, int SDC) 
        : SDA(SDA), SDC(SDC), 
          accX(0.0f), accY(0.0f), accZ(0.0f),
          gyroX(0.0f), gyroY(0.0f), gyroZ(0.0f),
          sweep(0.0f), elevation(0.0f), feather(0.0f) {}

    IMU::IMU() 
        : SDA(21), SDC(22), 
          accX(0.0f), accY(0.0f), accZ(0.0f),
          gyroX(0.0f), gyroY(0.0f), gyroZ(0.0f),
          sweep(0.0f), elevation(0.0f), feather(0.0f) {}

    bool IMU::begin() {
        Wire.begin(SDA, SDC);
        Wire.setClock(100000);

        if (!imu.begin_I2C(0x4B, &Wire) && !imu.begin_I2C(0x4A, &Wire)) {
            return false;
        }

        // Enable sensor reports (50 Hz interval / 20,000 uS)
        bool accOK  = imu.enableReport(SH2_ACCELEROMETER, 20000);
        bool gyroOK = imu.enableReport(SH2_GYROSCOPE_CALIBRATED, 20000);
        
        // Use GAME_ROTATION_VECTOR (6-DOF) instead of ROTATION_VECTOR (9-DOF)
        // This disables magnetometer to eliminate indoor/metallic yaw drift.
        bool quatOK = imu.enableReport(SH2_GAME_ROTATION_VECTOR, 20000);

        return accOK && gyroOK && quatOK;
    }

    bool IMU::stop() {
        bool accStopped  = imu.enableReport(SH2_ACCELEROMETER, 0);
        bool gyroStopped = imu.enableReport(SH2_GYROSCOPE_CALIBRATED, 0);
        bool quatStopped = imu.enableReport(SH2_GAME_ROTATION_VECTOR, 0);

        return accStopped && gyroStopped && quatStopped;
    }

    bool IMU::update() {
        bool newData = false;

        while (imu.getSensorEvent(&sensorValue)) {
            newData = true;

            switch (sensorValue.sensorId) {
                case SH2_ACCELEROMETER:
                    accX = sensorValue.un.accelerometer.x;
                    accY = sensorValue.un.accelerometer.y;
                    accZ = sensorValue.un.accelerometer.z;
                    break;

                case SH2_GYROSCOPE_CALIBRATED:
                    gyroX = sensorValue.un.gyroscope.x;
                    gyroY = sensorValue.un.gyroscope.y;
                    gyroZ = sensorValue.un.gyroscope.z;
                    break;

                case    SH2_GAME_ROTATION_VECTOR:
                    currentQuat.w = sensorValue.un.gameRotationVector.real;
                    currentQuat.x = sensorValue.un.gameRotationVector.i;
                    currentQuat.y = sensorValue.un.gameRotationVector.j;
                    currentQuat.z = sensorValue.un.gameRotationVector.k;
                    calculateOarAngles();
                    break;

                default:
                    break;
            }
        }

        return newData;
    }



    void IMU::tare() {
    // Store the conjugate (inverse) of the current unit quaternion
    refQuatInv = Quaternion(
        currentQuat.w,
        -currentQuat.x,
        -currentQuat.y,
        -currentQuat.z
    );

    // Immediately recompute angles so feather/elevation/sweep snap to 0.0
    calculateOarAngles();
    }

    void IMU::calculateOarAngles() {
    // Relative rotation in the oar's local frame: q_rel = refQuatInv * currentQuat
    float w = refQuatInv.w * currentQuat.w - refQuatInv.x * currentQuat.x - refQuatInv.y * currentQuat.y - refQuatInv.z * currentQuat.z;
    float x = refQuatInv.w * currentQuat.x + refQuatInv.x * currentQuat.w + refQuatInv.y * currentQuat.z - refQuatInv.z * currentQuat.y;
    float y = refQuatInv.w * currentQuat.y - refQuatInv.x * currentQuat.z + refQuatInv.y * currentQuat.w + refQuatInv.z * currentQuat.x;
    float z = refQuatInv.w * currentQuat.z + refQuatInv.x * currentQuat.y - refQuatInv.y * currentQuat.x + refQuatInv.z * currentQuat.w;

    // Oar mounting (IMU board flat against the shaft):
    //   IMU Y = vertical (oarlock pin) -> sweep / catch-finish
    //   IMU Z = board normal, horizontal and across the shaft -> elevation
    //   IMU X = along the shaft -> feather (blade twist)
    // Decompose q_rel as intrinsic Y-Z-X: R = Ry(sweep) * Rz(elevation) * Rx(feather).
    // Feather is the last rotation, so it stays accurate even at ~90 deg.

    // Sweep: rotation about Y. atan2(-R20, R00)
    sweep = atan2f(2.0f * (w * y - x * z), 1.0f - 2.0f * (y * y + z * z)) * RAD_TO_DEG;

    // Elevation: rotation about Z. asin(R10)
    float sinp = 2.0f * (x * y + w * z);
    if (fabsf(sinp) >= 1.0f) {
        elevation = copysignf(90.0f, sinp);
    } else {
        elevation = asinf(sinp) * RAD_TO_DEG;
    }

    // Feather: rotation about X (shaft axis). atan2(-R12, R11)
    feather = atan2f(2.0f * (w * x - y * z), 1.0f - 2.0f * (x * x + z * z)) * RAD_TO_DEG;
    }

    float IMU::get_sweep() const { return sweep; }
    float IMU::get_elevation() const { return elevation; }
    float IMU::get_feather() const { return feather; }
    float IMU::get_accX() const { return accX; }
    float IMU::get_accY() const { return accY; }
    float IMU::get_accZ() const { return accZ; }
    float IMU::get_gyroX() const { return gyroX; }
    float IMU::get_gyroY() const { return gyroY; }
    float IMU::get_gyroZ() const { return gyroZ; }
    Quaternion IMU::get_quaternion() const { return currentQuat; }

} // namespace Rowing