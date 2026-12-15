# dr_camera_fake

`dr_camera_fake` is an in-memory camera device intended for tests and simulations. It implements
both `dinrail::IMultipleImages` and `dinrail::IMultipleImagesSimulation`, and it is only built if
dinrail is compiled with the `DINRAIL_USES_OPENCV` CMake option set to `ON`.

## Parameters

| Group name | Parameter name | Type   | Units  | Default Value | Required | Description                                                       | Notes                                                |
|:----------:|:---------------|:------:|:------:|:-------------:|:--------:|:------------------------------------------------------------------|:-----------------------------------------------------|
| -          | width          | int    | pixels | 640           | No       | Width of the images that do not set their own                    | Must be greater than zero.                           |
| -          | height         | int    | pixels | 480           | No       | Height of the images that do not set their own                   | Must be greater than zero.                           |
| -          | test_pattern   | bool   | -      | `false`       | No       | Generate a test pattern at each call to `getImages()`            | Replaces the images set by the simulator, see below. |
| images     | -              | group  | -      | `rgb` and `depth` | No   | The images of the camera, with one subgroup for each of them     | The subgroup is named as the image.                  |
| images/*name* | format      | string | -      | `bgr8`        | No       | Format of the image: `bgr8`, `bgra8` or `depth16`                | See `dinrail::ImageFormat`.                          |
| images/*name* | width       | int    | pixels | `width`       | No       | Width of this image                                              | Must be greater than zero.                           |
| images/*name* | height      | int    | pixels | `height`      | No       | Height of this image                                             | Must be greater than zero.                           |

If the group `images` is not set, the camera has a `bgr8` image named `rgb` and a `depth16` image
named `depth`. For example, with the parameters of a YARP device:

~~~
(width 640) (height 480)
(images (left (format bgr8)) (right (format bgr8)) (depth (format depth16) (width 320) (height 240)))
~~~

## Simulation

The images are black, valid and with a zero stamp until a simulator supplies new ones with
`IMultipleImagesSimulation::setImages()`. The images (and their size and format), the states and the
stamps are returned as they were set, and nothing is acquired by any thread. The images of a call
that are not valid are rejected as a whole, with `InvalidArgument` if the format or the size does
not match, or `NotFound` if the image does not exist. The images that are not part of the call, and the
pixels of the images with state `ImageState::MISSING`, are left unchanged.

The pinhole intrinsics of each image have a horizontal field of view of 60 degrees and no
distortion, and the frame of each image is named `<name>_optical_frame`. They can be changed with
`setImageIntrinsics()` and `setImagesFrameNames()`. Each image frame is a valid reference frame for
`getImagesExtrinsics()`, with all the cameras in the same position, and the extrinsics for other
reference frames are the ones set with `setImagesExtrinsics()`.

## Test pattern

If `test_pattern` is `true`, each call to `getImages()` generates a new set of valid images with
the stamp of the system clock since the device was opened and an increasing sequence number: color
bars with a moving marker and the sequence number for the color images, and a depth ramp with a
closer moving block for the depth images. It is useful to test the consumers of the images, for
example the LiveKit devices, without a real camera.
