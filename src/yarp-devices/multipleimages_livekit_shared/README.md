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
| images          | group  | -     | -               | Yes      | One subgroup for each requested image, named as the image                                |

Each subgroup of `images` has the following parameters. The rate cannot be set for a single image: all
the images are sent together, so that they are synchronized.

| Parameter name | Type   | Units | Default Value | Required | Description                                                                  |
|:---------------|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------------------------------------|
| width          | int    | pixel | 0 (native)    | No       | Width of the image, together with height                                     |
| height         | int    | pixel | 0 (native)    | No       | Height of the image, together with width                                     |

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
* The server sends all the images of a client together, from the same acquisition, when at least
  `1/fps` has passed since the last time for that client. It does not read the images while there are
  no clients.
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
| `<client identity>/<image name>/depth`    | data  | DEPTH16 images: little-endian sequence number (32 bit), time in microseconds (64 bit), `width` and `height` (32 bit), then the pixels compressed without loss with RVL, see `encodeDepthFrame()` in `MultipleImagesLiveKitProtocol.h` |

The time of the stamps has the resolution of a microsecond on the network.

Requests and replies of the RPC methods `dinrail.multipleimages.configure`, `.get_intrinsics`,
`.get_frame_names` and `.get_extrinsics` are JSON, see `MultipleImagesLiveKitProtocol.h`. Video is
compressed by LiveKit with a lossy codec and without alpha channel, while the depth is lossless
and it uses much more bandwidth. RVL is fast, but its ratio depends on the image: expect a few times
smaller than the raw 2 bytes per pixel, and less with noisy sensors. If the data track cannot carry
the depth, the frames are dropped and the client reports it as not synchronized: choose a smaller
size or a lower rate.

The request of `configure` has two extensions that the NWC does not use, but that other clients
(such as the web page of [dr_multipleimages_web_viewer](../dr_multipleimages_web_viewer/README.md)) do:

* An image can have `"render": "colormap"`, with an optional depth range in millimetres (`range_min` and
  `range_max`, both 0 or missing for the default 200 to 5000 mm). A DEPTH16 image is then sent as a
  color video, in the track `<client identity>/<image name>` (the reply says `bgr8`), instead of the
  lossless data track. It is lossy, but a browser can show it.
* An empty list of images stops the streaming to the client, and it is accepted.

The LiveKit SDK does not allow to restrict who can subscribe to the tracks of a server, so a client
that knows the name of the tracks of another one can receive its images. Use separate rooms for
clients that must not see each other.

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

## Building and testing

The LiveKit C++ SDK is not available in conda-forge, so it must be installed separately (for example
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
