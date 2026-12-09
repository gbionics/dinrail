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

service BatteryYARPRPC
{
  BatteryYARPInfo getBatteryInfo();
}