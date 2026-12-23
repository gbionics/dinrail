# dr_multipleimages_web_viewer

`dr_multipleimages_web_viewer` shows the images of a `dinrail::IMultipleImages` device in a web
browser, with nothing to install on the computer that shows them. It can be attached to any device
that implements the interface: a physical camera, `dr_camera_fake`, or
`dr_multipleimages_nwc_livekit` to see the cameras of a remote robot.

It is built with the other LiveKit devices, if dinrail is compiled with `DINRAIL_USES_YARP`,
`DINRAIL_USES_OPENCV` and `DINRAIL_USES_LIVEKIT` set to `ON`. It also needs
[cpp-httplib](https://github.com/yhirose/cpp-httplib) and OpenSSL.

## Quick start

1. Start a LiveKit server. For a first try, `livekit-server --dev` is enough.
2. Run the device attached to a camera, for example the fake camera of
   [webViewer_fake_camera.xml](../../yarp-tools/dinrail-runner/examples/webViewer_fake_camera.xml):

   ```
   dinrail-runner --config webViewer_fake_camera.xml
   ```

3. Open <http://localhost:8080> in a browser.

The page shows a card for each image of the camera, arranged in the grid that makes the images
largest in the window (for example 2x2 for four images), with its state (`valid`, `not synchronized` or
`missing`), format, size, stamp, and the size and rate of the video displayed by the browser.
The rate has two measured values, both over the last seconds: `@ X fps` is how many times per second
the stamp of the image really changes, sampled by the device at its `fps`, and `(Y frames/s
received)` is how many video frames the browser displays. They differ when the camera is slower than
the device, or stops: the device keeps sending the last image, so `Y` can stay high while `X` is `0.0`.
`X` is `-` until it is measured (a couple of seconds after the first browser connects). **Zoom** shrinks
the view without changing the stream resolution or rate.
A checkbox turns
each image on and off: images that are off are not read, rendered or sent to that browser, and their
card shrinks to its header, in a strip above the others, so the images that are on get more space.
DEPTH16
images are shown with colors (near is warm, far is cold, black has no measurement).

To show the images of a remote robot, attach the viewer to a `dr_multipleimages_nwc_livekit`, as in
[livekit_camera_nwc_viewer.xml](../../yarp-tools/dinrail-runner/examples/livekit_camera_nwc_viewer.xml)
(the robot runs [livekit_camera_nws.xml](../../yarp-tools/dinrail-runner/examples/livekit_camera_nws.xml)).
Then the viewer, the client and the server are three participants of the same room, so their
identities must be different: set `server_identity` of the viewer to something other than `robot`.

## Parameters

| Parameter name       | Type   | Units   | Default Value                            | Required | Description                                                                                     |
|:---------------------|:------:|:-------:|:----------------------------------------:|:--------:|:------------------------------------------------------------------------------------------------|
| port                 | int    | -       | 8080                                     | No       | Port of the web server, 0 to use a free one                                                     |
| bind_address         | string | -       | `127.0.0.1`                              | No       | Address of the web server, see [Security](#security)                                            |
| url                  | string | -       | `LIVEKIT_URL` or `ws://127.0.0.1:7880`   | No       | URL of the LiveKit server that this device connects to                                          |
| public_url           | string | -       | see below                                | No       | URL of the LiveKit server for the browsers                                                      |
| room_name            | string | -       | `dinrail`                                | No       | Room of the LiveKit server                                                                      |
| server_identity      | string | -       | `robot`                                  | No       | Identity of this device in the room                                                             |
| api_key              | string | -       | `LIVEKIT_API_KEY`                        | Yes (*)  | API key of the LiveKit server, to create the tokens                                             |
| api_secret           | string | -       | `LIVEKIT_API_SECRET`                     | Yes (*)  | API secret of the LiveKit server, to sign the tokens. It is never sent to the browsers          |
| token_validity       | double | s       | 600                                      | No       | Time in which the token of a browser can be used to join the room                               |
| fps                  | double | Hz      | 30                                       | No       | Maximum rate of the images, it limits the rate of the browsers                                  |
| fps_options          | list of doubles | Hz | `(1 5 10 15 30)`                      | No       | Positive values offered by the Rate control                                                     |
| default_fps          | double | Hz      | 10                                       | No       | Initial Rate selection, still limited by `fps`                                                  |
| width_options        | list of ints | px | `(0 1280 640 320)`                      | No       | Maximum widths offered by the Size control; `0` means native resolution                         |
| default_width        | int    | px      | 640                                      | No       | Initial Size selection; `0` means native resolution                                            |
| max_clients          | int    | -       | 8                                        | No       | Maximum number of browsers at the same time                                                     |
| max_total_pixel_rate | double | pixel/s | 0 (no limit)                             | No       | Maximum sum, over all the browsers and images, of `width * height * fps`                        |
| depth_min            | double | mm      | 200                                      | No       | Nearest distance of the colors used for the depth images                                        |
| depth_max            | double | mm      | 5000                                     | No       | Farthest distance of the colors used for the depth images                                       |

(*) If `api_key` and `api_secret` are missing and `url` is on this machine, the default credentials of
`livekit-server --dev` (`devkey` and `secret`) are used, with a warning. Otherwise the device does not open.

If a custom list does not include the built-in initial selection and no explicit default is set,
the first item is selected. An explicit default is added to the list if not already present.
For example, in a `dinrail-runner` device configuration:

```xml
<param name="fps_options">(2 5 12.5)</param>
<param name="default_fps">5</param>
<param name="width_options">(0 960 480)</param>
<param name="default_width">480</param>
```

If `public_url` is not set, the browsers connect to the LiveKit server at the same host that they used to
open the page, with the scheme and port of `url`, if `url` is on this machine. For example, with
`url` set to `ws://127.0.0.1:7880` and the page opened at `http://192.168.1.10:8080`, the browser
connects to `ws://192.168.1.10:7880`. A `url` of another machine is used as it is.

## Options in the URL of the page

| Option      | Example       | Description                                                                               |
|:------------|:--------------|:------------------------------------------------------------------------------------------|
| `images`    | `rgb,depth`   | Images that are initially on. By default all of them                                      |
| `fps`       | `5`           | Overrides the configured initial Rate, still limited by the device's `fps`                |
| `width`     | `320`         | Overrides the configured initial maximum width, keeping the aspect ratio; 0 means native |
| `depth_min` | `300`         | Nearest distance of the colors of the depth, in millimetres                               |
| `depth_max` | `3000`        | Farthest distance of the colors of the depth, in millimetres                              |

For example: `http://robot:8080/?images=rgb&fps=5&width=320`. Rate and size can also be changed
in the page.

## How it works

The device has two parts:

* a web server (cpp-httplib) that serves the page, that is embedded in the device, together with the
  LiveKit JavaScript client (see [web/README.md](web/README.md) to update it), and the endpoints
  `POST /api/session` (the address of the LiveKit server and a token for the browser),
  `GET /api/images` (the images of the camera, polled by the page) and `GET /api/health`;
* the streaming of the images, that is the one of `dr_multipleimages_nws_livekit`: each browser joins
  the room as a client, asks the images, size and rate that it wants with the RPC of the NWS, and
  receives tracks only for itself. The page removes images no longer listed by the viewer and sends
  its request again if the streaming participant rejoins. Images are only read and encoded while
  there are browsers, and the limits `max_clients` and `max_total_pixel_rate` apply. The depth is sent
  as a color video, a rendering that the browser can show, and that is lossy: use
  `dr_multipleimages_nwc_livekit` to receive the measurements.

Tokens are created by the device with the API key and secret of the LiveKit server (JWT, HS256), so
the secret never leaves it. The token of a browser can only receive tracks (it cannot publish video),
but it needs to send data for the RPC. Its validity only limits the time in which it can be used to join
the room: it does not disconnect a browser that is already connected.

## Security

There is no authentication or encryption (HTTP and not HTTPS). By default the server only listens on
`127.0.0.1`, so only the computer of the device can open the page. If `bind_address` is `0.0.0.0` (or
the address of a network interface), everyone who can reach the port can see the images and
get a token for the room. Use it only in trusted networks, or behind a reverse proxy that adds
authentication and HTTPS.

## Tests

`harness_device_DinRailMultipleImagesWebViewer` tests the web server, the tokens, the sessions and
the streaming with a mock of LiveKit and `dr_camera_fake`, so it does not need a LiveKit server. The
JavaScript of the page is not run by the tests: to check it, use the example above in a browser.
