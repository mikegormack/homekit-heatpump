#pragma once

// Fixed list of selectable timezones (index is stored in NVS "storage"/"tz_idx").
int         timezone_count();
const char *timezone_name(int idx);
const char *timezone_posix(int idx);

int  timezone_load();       // saved index, 0 if none
void timezone_apply(int idx); // set TZ and save
