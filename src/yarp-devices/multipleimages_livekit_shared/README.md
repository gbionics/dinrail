# dr_multipleimages_nws_livekit and dr_multipleimages_nwc_livekit

These YARP devices stream the images of a `dinrail::IMultipleImages` device over the network
using [LiveKit](https://livekit.io) (WebRTC), following the
[LiveKit teleoperation robot guide](https://docs.livekit.io/robotics/teleop/robot/).
They are only built if dinrail is compiled with `DINRAIL_USES_YARP`, `DINRAIL_USES_OPENCV` and
`DINRAIL_USES_LIVEKIT` set to `ON`.

* `dr_multipleimages_nws_livekit` (network wrapper server) joins a LiveKit room, and it is attached
  to the device that provides the images, for example with `yarprobotinterface`.
* `dr_multipleimages_nwc_livekit` (network wrapper client) joins the same room and it implements
  `dinrail::IMultipleImages` for the images that it requested.

A room can have several servers (each one with its own identity), and each server can have several
clients. Each client chooses the images that it needs, with their size and the common rate, so that the
bandwidth can be tuned separately for each of them.

## Parameters of dr_multipleimages_nws_livekit

| Parameter name       | Type   | Units   | Default Value   | Required | Description                                                                                          |
|:---------------------|:------:|:-------:|:---------------:|:--------:|:-----------------------------------------------------------------------------------------------------|
| url                  | string | -       | `LIVEKIT_URL`   | No       | URL of the LiveKit server, default `ws://127.0.0.1:7880`                                             |
| token                | string | -       | `LIVEKIT_TOKEN` | No (*)   | Access token of the server participant, that determines the room and the identity of the server      |
| api_key              | string | -       | `LIVEKIT_API_KEY` | No (*) | API key used to create the token if `token` is not set                                               |
| api_secret           | string | -       | `LIVEKIT_API_SECRET` | No (*) | API secret used to create the token if `token` is not set                                         |
| identity             | string | -       | `robot`         | No       | Identity of the server in the token that is created                                                  |
| room_name            | string | -       | `dinrail`       | No       | Room of the token that is created. Otherwise, if set, the device fails to open if the room of the token is different |
| fps                  | double | Hz      | 30              | No       | Maximum rate of the images: the rate at which they are read, and the highest that a client can request |
| max_clients          | int    | -       | 4               | No       | Maximum number of clients at the same time                                                           |
| video_codec          | string | -       | (SDK default)   | No       | Codec of the video tracks: `vp8`, `vp9`, `h264`, `h265` or `av1`. A client can set its own for each image, see [Codecs](#codecs) |
| packing_threads      | int    | -       | 0 (OpenCV)      | No       | Maximum number of threads used to pack the depth images of the clients that request `lossy`: 0 lets OpenCV choose (usually all the cores), 1 uses the calling thread |
| depth_video_bitrate  | int    | kbit/s  | 0 (automatic)   | No       | Bitrate of each depth image that a client requests as `lossy`. 0 is 0.35 bit per pixel at the rate of the client (at least 1000, at most 100000) |
| max_total_pixel_rate | double | pixel/s | 0 (no limit)    | No       | Maximum sum, over all the clients and images, of `width * height * fps`                              |

(*) If the parameter is missing, the environment variable in the default value column is used. Either
the token or the API key and secret are required, see [Authentication](#authentication).

## Parameters of dr_multipleimages_nwc_livekit

| Parameter name  | Type   | Units | Default Value   | Required | Description                                                                              |
|:----------------|:------:|:-----:|:---------------:|:--------:|:-----------------------------------------------------------------------------------------|
| url             | string | -     | `LIVEKIT_URL`   | No       | URL of the LiveKit server, default `ws://127.0.0.1:7880`                                 |
| token           | string | -     | `LIVEKIT_TOKEN` | No (*)   | Access token of the client. Its identity must be unique in the room                      |
| api_key         | string | -     | `LIVEKIT_API_KEY` | No (*) | API key used to create the token if `token` is not set                                   |
| api_secret      | string | -     | `LIVEKIT_API_SECRET` | No (*) | API secret used to create the token if `token` is not set                             |
| identity        | string | -     | `client-<random>` | No     | Identity of the client in the token that is created. It must be unique in the room       |
| room_name       | string | -     | `dinrail`       | No       | Room of the token that is created. Otherwise, if set, the device fails to open if the room of the token is different |
| server_identity | string | -     | -               | Yes      | Identity of the participant running `dr_multipleimages_nws_livekit`                      |
| fps             | double | Hz    | `fps` of the server | No   | Rate of all the images, at most the `fps` of the server. Without it, the server sends at its `fps` |
| sync_tolerance  | double | s     | 0.01            | No       | Maximum difference between the stamps of two images to consider them synchronized       |
| packing_threads | int    | -     | 0 (OpenCV)      | No       | Maximum number of threads used to unpack the `lossy` depth images: 0 lets OpenCV choose (usually all the cores), 1 uses the calling thread |
| images          | group  | -     | -               | Yes      | One subgroup for each requested image, named as the image                                |

Each subgroup of `images` has these parameters for every image. The rate cannot be set for a single
image: all the images are sent together, so that they are synchronized.

| Parameter name | Type   | Units | Default Value | Required | Description                                                                  |
|:---------------|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------------------------------------|
| width          | int    | pixel | 0 (native)    | No       | Width of the image, together with height                                     |
| height         | int    | pixel | 0 (native)    | No       | Height of the image, together with width                                     |
| codec          | string | -     | `video_codec` of the server | No | Codec of the video track, see [Codecs](#codecs). Not for a depth image that is sent without loss, as it is not a video |
| group          | string | -     | -             | No       | Name of a group of images that are sent as a single image, see [Groups](#groups)  |

The images that are not depth images are always sent as a video, with a lossy codec. A depth image has
these additional parameters, that **only a depth image can have**: the device fails to open if another
image has any of them.

| Parameter name | Type   | Units | Default Value | Required | Description                                                                  |
|:---------------|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------------------------------------|
| encoding       | string | -     | `lossless`    | No       | `lossless` sends the depth as it is, `lossy` packs it in a video, see [Lossy depth](#lossy-depth) |
| range_m        | double | m     | 5             | No       | Only with `lossy`: distance up to which the quantization step is almost constant |
| step_mm        | double | mm    | 2             | No       | Only with `lossy`: quantization step of the depth close to the sensor        |

`range_m` and `step_mm` without `lossy` are an error too, for any image. The device also fails to open if `codec` is
unknown or set for a lossless depth image.
For example, in a `yarprobotinterface` xml file:

~~~xml
<device type="dr_multipleimages_nwc_livekit" name="camera_client">
  <param name="url">wss://my-project.livekit.cloud</param>
  <param name="server_identity">robot</param>
  <param name="fps">15</param>
  <group name="images">
    <group name="rgb"><param name="width">640</param><param name="height">480</param></group>
    <group name="depth"><param name="width">320</param><param name="height">240</param></group>
  </group>
</device>
~~~

## Behaviour

* The client sends its request to the server with a LiveKit RPC. The server rejects the whole request,
  and the client fails to open, if an image does not exist or it is not available yet, if the size is
  larger than the native one, if the rate is higher than the `fps` of the server, or if `max_clients` or
  `max_total_pixel_rate` would be exceeded. The request cannot be changed while the device is open.
* The server crops each image to the aspect ratio of the requested size (symmetrically), and resizes it
  (with nearest neighbour interpolation for the depth, not to create measurements). The intrinsics
  returned by the client are the ones of the image that it receives. The frame names and the
  extrinsics are the same of the device, but only for the requested images.
* The server sends all the images of a client together, from the same acquisition, on the read cycle
  closest to each scheduled send. The schedule advances by `1/fps` for that client, and missed sends
  are not replayed. It does not read the images while there are no clients.
* The server reads the images at fixed times, with a precise timer.
* Nothing is published for a client until its request was accepted and the tracks are ready, so
  `getImages()` of the client reports the images as `ImageState::MISSING` until then. After a
  disconnection of the client or the server, the client sends its request again.
* The stamp of each image is the one read by the server, and it travels in the same frame as the
  image (see below), so it can never be separated from it or lost on its own. The images that were
  sent together travel on different tracks, so they do not arrive together: `getImages()` returns the
  most recent set of frames whose stamps differ by at most `sync_tolerance`, looking back for at
  most 1.5 periods of the rate. If there is none, for example because an image was not provided or it
  was lost, it returns the most recent frame of each image: the stamp of the set is the most recent one,
  and the images that differ from it by more than `sync_tolerance` are `ImageState::NOT_SYNCHRONIZED`,
  each with its own stamp.

## Wire protocol

For each client, identified by the identity in its token, the server publishes:

| Track                                     | Type  | Content                                                                          |
|:------------------------------------------|:-----:|:---------------------------------------------------------------------------------|
| `<client identity>/<image name>`          | video | BGR8 and BGRA8 images, as RGBA frames. The stamp is in the frame metadata: the sequence number in `frame_id` and the time in microseconds in `user_timestamp` |
| `<client identity>/<image name>`          | video | DEPTH16 images that were requested as `lossy` (`"render": "packed"`), as I420 frames, see [Lossy depth](#lossy-depth). The stamp is in the frame metadata as for the other videos |
| `<client identity>/<image name>/depth`    | byte stream | DEPTH16 images sent without loss, only to the client. Each stream is a message with the stamp (sequence number and time in microseconds), the size of the image, and the range of pixels of the message, then these pixels compressed without loss with RVL, see `DepthChunk` in `MultipleImagesLiveKitProtocol.h` |
| `<client identity>/group/<group>` and `<client identity>/group/<group>/depth` | video, byte stream | The same as above, for the images that were requested in a [group](#groups): the image of the track has all of them |

The time of the stamps has the resolution of a microsecond on the network.

Requests and replies of the RPC methods `dinrail.multipleimages.configure`, `.get_intrinsics`,
`.get_frame_names` and `.get_extrinsics` are JSON, see `MultipleImagesLiveKitProtocol.h`. Video is
compressed by LiveKit with a lossy codec and without alpha channel.

A lossless depth image is sent as a reliable byte stream (a LiveKit data stream) to the client that
requested it, so it is received complete, in a topic named after the track.
The image is compressed with RVL and it is a single message. The throughput is still limited: if the previous image has not
been sent when a new one is due, the new one is skipped, so the rate that a client receives can be lower
than the requested one, and the depth needs a smaller size or rate, or the `lossy` encoding. For example,
with the noisy synthetic scenes of `LossyDepthReport` (150 to 430 KB per 640x480 image), a client received
29 Hz at 320x240 when requesting 30 Hz, 10 Hz at 640x480 when requesting 10 Hz, 17 Hz when requesting 30 Hz,
and 6 to 7 Hz at 1280x720. Real depth compresses better. A client discards, with a warning, an image that
arrives incomplete.
The request of `configure` can have these options for an image. The NWC uses the first two, and other
clients, such as the web page of [dr_multipleimages_web_viewer](../dr_multipleimages_web_viewer/README.md),
use the others:

* A DEPTH16 image can have `"render": "lossless"`, the same as no `render`, but only a depth image is
  accepted with it: the NWC sends it when `encoding lossless` is set.
* An image can have `"render": "packed"`, with the optional `pack_range_mm` and `pack_step_mm`: a DEPTH16
  image with an even size is sent as a video, see [Lossy depth](#lossy-depth). The reply has the
  parameters that the server used.
* An image can have `"render": "colormap"`, with an optional depth range in millimetres (`range_min` and
  `range_max`, both 0 or missing for the default 200 to 5000 mm). A DEPTH16 image is then sent as a
  color video, in the track `<client identity>/<image name>` (the reply says `bgr8`), instead of the
  lossless byte stream. It is lossy, but a browser can show it.
* An empty list of images stops the streaming to the client, and it is accepted.

The LiveKit SDK does not allow to restrict who can subscribe to the tracks of a server, so a client
that knows the name of the tracks of another one can receive its images. Use separate rooms for
clients that must not see each other.

## Lossy depth

A depth image requested with `encoding lossy` travels in a video track instead of a byte stream, so
the codec of the video (with its rate control and its recovery from the loss of packets) gives a
constant rate and a bounded bandwidth, at the price of an approximation of the depth. Unlike the lossless
mode, no image is incomplete or skipped when the network is slow: the image is as precise as the
bitrate (`depth_video_bitrate`) allows. The size of the image must be even.

A video codec has 8 bits per sample and it adds noise, so the depth is split in two parts, see
`DepthPacking`:

* The depth is quantized with a step that is `step_mm` close to the sensor and grows with the square of
  the distance beyond `range_m`, as the noise of the stereo and structured light sensors does. The
  quantized value is a code up to about 3700 for the default parameters, and 0 is for the pixels without
  measurement, that are kept. The server rejects settings whose maximum code is outside 256 to 65535.
* The luma plane of the video has a coarse version of the code. The two chroma planes have the sine
  and the cosine of the position of the code inside a period of a quarter of the codes, for each block of
  2x2 pixels. The phase is much more robust to noise than a sample, so the client finds the period with
  the luma and the fine value with the chroma. Where the chroma is not reliable (a depth edge) it only
  uses the luma. The frames are pushed and received as I420, so the codec gets the values unchanged.

Measured with the real SDK and `livekit-server --dev` on localhost (VP8, the default codec of the SDK, 30
Hz requested), with a synthetic scene with 0.1% of noise, `LossyDepthReport` in the test of the NWC:

| Scene                       | 640x480, 3.2 Mbit/s: rms error | 1280x720, 12 Mbit/s: rms error |
|:----------------------------|:------------------------------:|:------------------------------:|
| Floor from 0.6 to 8 m       | 14 mm                          | 28 mm                          |
| Everything close (0.5 m)    | 2.6 mm                         | 5 mm                           |
| Everything far (10 to 12 m) | 21 mm                          | 67 mm                          |
| Nearly empty                | 5 mm                           | 44 mm                          |
| Waves of 1.7 m amplitude    | 86 mm                          | 95 mm                          |

The error of the very steep waves (a slope of about 280 mm per pixel) is the one of the chroma blocks,
and a few pixels at the edges of a depth discontinuity can be wrong by a large amount, or change
their validity: a lossy video cannot preserve them. Use the lossless encoding when this is not
acceptable. Packing or unpacking a 720p image takes about 4 ms on a desktop CPU, using all its cores (`packing_threads` limits them). The
rate was limited by the timer of the server on Windows (about 28 Hz for the video too).

## Groups

The images of a client are sent on different tracks, so they do not arrive together, and `getImages()` has to
match them with `sync_tolerance`. Images of the same format can be sent as a single image with the `group`
parameter, so that they travel in the same frame and are always synchronized. The NWC separates them, so the
user gets the same images as without the group, with the intrinsics, frame names and extrinsics of each one:

~~~xml
<group name="images">
  <group name="left"><param name="width">640</param><param name="height">480</param><param name="group">stereo</param></group>
  <group name="right"><param name="width">640</param><param name="height">480</param><param name="group">stereo</param></group>
  <group name="depth"/>
</group>
~~~

* The images of a group must have the same format, `encoding`, `range_m`, `step_mm` and `codec`. After the
  cropping and resizing they must have the same width, and then they are stacked vertically, or the same
  height, and then they are placed side by side. Otherwise the server rejects the request.
* A group is a single image, so it is sent as a video track (lossless depth: as a message) named
  `<client identity>/group/<group>`, with the stamp of the device. The server sends the
  group only when all its images are valid, that is available and synchronized in the device, so
  that they have the same stamp. A video of a group has the size of the whole image,
  and a lossless depth group must have at most 2^24 pixels.
* In the protocol, the request has `"group"` for each image, and the reply has `"group"`, the position
  `"x"`, `"y"` of the image and the size `"frame_width"`, `"frame_height"` of the track (the whole image if
  they are missing or 0).

## Codecs

RGB images, colormaps and `lossy` depth are sent in video tracks, encoded with `video_codec` of the server
or with the `codec` of the image, if the client sets it (`vp8`, `vp9`, `h264`, `h265` or `av1`). Without
either, the SDK chooses (VP8). The server rejects an unknown codec, and a codec for a lossless depth image,
that is not a video. The reply reports the codec that was used, and the receiver must be able to decode it
(the web viewer does not choose one).

For `lossy` depth in a local test, AV1 and VP8 had the lowest error, H264 was similar, and VP9 was clearly worse
(large errors at edges): prefer AV1 or VP8.

## Authentication

The devices use the token that they are given (`token` or `LIVEKIT_TOKEN`). Tokens can be created by
a trusted service with the API key and secret of the LiveKit server, for example with
`lk token create --join --room my-room -i robot --grant '{"canPublish":true,"canPublishData":true,"canSubscribe":true}'`.

As a convenience, if there is no token, the devices create one themselves (valid for 24 hours to join) from
`api_key` and `api_secret` (or `LIVEKIT_API_KEY` and `LIVEKIT_API_SECRET`). This is meant for
trusted machines: the secret must not be given to untrusted ones. If the server is on this machine
(`localhost`, `127.0.0.1`...) and no credentials are given, the ones of `livekit-server --dev`
(`devkey` and `secret`) are used, with a warning, so the devices work out of the box with it.

The server and each client need a different identity, and all of them need to publish and subscribe.
See [livekit_camera_nws.xml](../../yarp-tools/dinrail-runner/examples/livekit_camera_nws.xml) and
[livekit_camera_nwc_viewer.xml](../../yarp-tools/dinrail-runner/examples/livekit_camera_nwc_viewer.xml)
for an example of a robot and of a client with a web viewer.

Within a process, the LiveKit devices share the SDK. Closing one device does not shut down the SDK
while another device is still using it. When dinrail initialized the SDK, it shuts it down after the
last room and its publishers are released.

## Building and testing

The LiveKit C++ SDK 1.14 or newer is required to cancel stalled byte-stream reads during shutdown.
It is not available in conda-forge, so it must be installed separately (for example
from the [prebuilt releases](https://github.com/livekit/client-sdk-cpp/releases)): CMake fails if it is
not found, so add its prefix to `CMAKE_PREFIX_PATH` or set `LiveKit_DIR` to its `lib/cmake/LiveKit`
folder. Its shared libraries (`livekit` and `livekit_ffi`) are not copied or installed by dinrail, so
they must be found at runtime like any other dependency (for example in `PATH` on Windows or
`LD_LIBRARY_PATH` on Linux, or installed in the prefix of the environment). The `pixi` tasks do not
enable `DINRAIL_USES_LIVEKIT`, so add it to the configure arguments once the SDK is installed.
The tests run with a mock of LiveKit, using `dr_camera_fake` as source of images, so they
do not need a server. To also try the SDK, start `livekit-server --dev` and run
`harness_device_DinRailMultipleImagesLiveKit "[.livekit_server]"` with `LIVEKIT_URL`,
`LIVEKIT_SERVER_TOKEN`, `LIVEKIT_SERVER_IDENTITY` and `LIVEKIT_CLIENT_TOKEN` set.
