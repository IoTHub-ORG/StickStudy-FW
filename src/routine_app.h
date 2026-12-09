#pragma once
#include <Arduino.h>
#include <vector>

struct RoutineTask {
    bool done;
    String timeStr; // e.g. "06:30"
    String desc;    // Auto-marquees smoothly if longer than 17 chars
};

std::vector<RoutineTask> routineLoad();
void routineSave(const std::vector<RoutineTask>& tasks);
void appRoutineRun();
