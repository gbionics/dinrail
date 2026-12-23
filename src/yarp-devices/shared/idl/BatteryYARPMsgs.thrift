namespace yarp dinrail

struct BatteryYARPEvent
{
  1: i64 timestamp_ns;
  2: i64 code;
}

struct BatteryYARPEvents
{
  1: i32 status_code = 14;
  2: list<BatteryYARPEvent> events;
}

struct BatteryYARPInfo
{
  1: i32 status_code = 14;
  2: string info;
}

struct BatteryYARPStatus
{
  1: i32 status_code = 14;
  2: i32 battery_status = 4;
}

service BatteryYARPRPC
{
  BatteryYARPInfo getBatteryInfo();
  BatteryYARPStatus getBatteryStatus();
}