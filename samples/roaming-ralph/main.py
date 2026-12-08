#!/usr/bin/env python

# Author: Ryan Myers
# Models: Jeff Styers, Reagan Heller
#
# Last Updated: 2015-03-13
#
# This tutorial provides an example of creating a character
# and having it walk around on uneven terrain, as well
# as implementing a fully rotatable camera.

from direct.showbase.ShowBase import ShowBase
from panda3d.core import CollisionTraverser, CollisionNode
from panda3d.core import CollisionHandlerQueue, CollisionRay
from panda3d.core import CollisionHandlerPusher, CollisionSphere
from panda3d.core import Filename, AmbientLight, DirectionalLight
from panda3d.core import PandaNode, NodePath, Camera, TextNode
from panda3d.core import CollideMask, Shader, Upscaler, RayTracingScene
from panda3d.core import ClockObject, loadPrcFileData
from panda3d.core import ConfigVariableString, LColor, LVector3
from direct.gui.OnscreenText import OnscreenText
from direct.actor.Actor import Actor
import random
import sys
import os
import math

# Upscale the scene with the best upscaler that the graphics card supports,
# such as DLSS on an NVIDIA RTX card, and enable hardware ray tracing if the
# renderer and the graphics card support it.  On other systems, the sample
# runs without them.
loadPrcFileData("", "upscaler auto")
loadPrcFileData("", "vulkan-ray-tracing auto")

# The quality modes that the [2] key cycles through.
QUALITIES = [
    ("Quality", Upscaler.Q_quality),
    ("Balanced", Upscaler.Q_balanced),
    ("Performance", Upscaler.Q_performance),
    ("Ultra Performance", Upscaler.Q_ultra_performance),
    ("Native", Upscaler.Q_native),
]

# The times of day that the [T] key cycles through.  Each one gives the hour,
# the direction of the sun as an angle around the vertical axis and an
# elevation above the horizon, and the colors of the sunlight, the ambient
# light and the sky.  Times in between are interpolated.  The time can also be
# chosen at startup, with "ralph-time-of-day morning", "noon" or "sunset" (or
# an hour between 8 and 18) in a .prc file.
TIMES_OF_DAY = [
    # name,     hour, azimuth, elevation, sun, ambient, sky
    ("Morning",  8.0, 135.0, 20.0, (1.00, 0.86, 0.68), (0.28, 0.30, 0.38),
     (0.66, 0.78, 0.90)),
    ("Noon",    12.0,  45.0, 35.0, (1.00, 1.00, 1.00), (0.30, 0.30, 0.30),
     (0.53, 0.80, 0.92)),
    ("Sunset",  18.0, -45.0, 12.0, (1.10, 0.66, 0.36), (0.42, 0.32, 0.42),
     (0.96, 0.60, 0.42)),
]

# Function to put instructions on the screen.
def addInstructions(pos, msg):
    return OnscreenText(text=msg, style=1, fg=(1, 1, 1, 1), scale=.05,
                        shadow=(0, 0, 0, 1), parent=base.a2dTopLeft,
                        pos=(0.08, -pos - 0.04), align=TextNode.ALeft)

# Function to put title on the screen.
def addTitle(text):
    return OnscreenText(text=text, style=1, fg=(1, 1, 1, 1), scale=.07,
                        parent=base.a2dBottomRight, align=TextNode.ARight,
                        pos=(-0.1, 0.09), shadow=(0, 0, 0, 1))


class RoamingRalphDemo(ShowBase):
    def __init__(self):
        # Set up the window, camera, etc.
        ShowBase.__init__(self)

        # This is used to store which keys are currently pressed.
        self.keyMap = {
            "left": 0,
            "right": 0,
            "forward": 0,
            "backward": 0,
            "cam-left": 0,
            "cam-right": 0,
        }

        # Post the instructions
        self.title = addTitle(
            "Panda3D Tutorial: Roaming Ralph (Walking on Uneven Terrain)")
        self.inst1 = addInstructions(0.06, "[ESC]: Quit")
        self.inst2 = addInstructions(0.12, "[Left Arrow]: Rotate Ralph Left")
        self.inst3 = addInstructions(0.18, "[Right Arrow]: Rotate Ralph Right")
        self.inst4 = addInstructions(0.24, "[Up Arrow]: Run Ralph Forward")
        self.inst5 = addInstructions(0.30, "[Down Arrow]: Walk Ralph Backward")
        self.inst6 = addInstructions(0.36, "[A]: Rotate Camera Left")
        self.inst7 = addInstructions(0.42, "[S]: Rotate Camera Right")
        self.inst8 = addInstructions(0.48, "")
        self.inst9 = addInstructions(0.54, "")
        self.inst10 = addInstructions(0.60, "")
        self.inst11 = addInstructions(0.66, "")
        self.inst12 = addInstructions(0.72, "")

        # Set up the environment
        #
        # This environment model contains collision meshes.  If you look
        # in the egg file, you will see the following:
        #
        #    <Collide> { Polyset keep descend }
        #
        # This tag causes the following mesh to be converted to a collision
        # mesh -- a mesh which is optimized for collision, not rendering.
        # It also keeps the original mesh, so there are now two copies ---
        # one optimized for rendering, one for collisions.

        self.environ = loader.loadModel("models/world")
        self.environ.reparentTo(render)

        # We do not have a skybox, so we will just use a sky blue background color
        self.setBackgroundColor(0.53, 0.80, 0.92, 1)

        # Create the main character, Ralph

        ralphStartPos = self.environ.find("**/start_point").getPos()
        self.ralph = Actor("models/ralph",
                           {"run": "models/ralph-run",
                            "walk": "models/ralph-walk"})
        self.ralph.reparentTo(render)
        self.ralph.setScale(.2)
        self.ralph.setPos(ralphStartPos + (0, 0, 1.5))

        # Create a floater object, which floats 2 units above ralph.  We
        # use this as a target for the camera to look at.

        self.floater = NodePath(PandaNode("floater"))
        self.floater.reparentTo(self.ralph)
        self.floater.setZ(2.0)

        # Accept the control keys for movement and rotation

        self.accept("escape", sys.exit)
        self.accept("arrow_left", self.setKey, ["left", True])
        self.accept("arrow_right", self.setKey, ["right", True])
        self.accept("arrow_up", self.setKey, ["forward", True])
        self.accept("arrow_down", self.setKey, ["backward", True])
        self.accept("a", self.setKey, ["cam-left", True])
        self.accept("s", self.setKey, ["cam-right", True])
        self.accept("arrow_left-up", self.setKey, ["left", False])
        self.accept("arrow_right-up", self.setKey, ["right", False])
        self.accept("arrow_up-up", self.setKey, ["forward", False])
        self.accept("arrow_down-up", self.setKey, ["backward", False])
        self.accept("a-up", self.setKey, ["cam-left", False])
        self.accept("s-up", self.setKey, ["cam-right", False])

        taskMgr.add(self.move, "moveTask")

        # Set up the camera
        self.disableMouse()
        self.camera.setPos(self.ralph.getX(), self.ralph.getY() + 10, 2)

        self.cTrav = CollisionTraverser()

        # Use a CollisionHandlerPusher to handle collisions between Ralph and
        # the environment. Ralph is added as a "from" object which will be
        # "pushed" out of the environment if he walks into obstacles.
        #
        # Ralph is composed of two spheres, one around the torso and one
        # around the head.  They are slightly oversized since we want Ralph to
        # keep some distance from obstacles.
        self.ralphCol = CollisionNode('ralph')
        self.ralphCol.addSolid(CollisionSphere(center=(0, 0, 2), radius=1.5))
        self.ralphCol.addSolid(CollisionSphere(center=(0, -0.25, 4), radius=1.5))
        self.ralphCol.setFromCollideMask(CollideMask.bit(0))
        self.ralphCol.setIntoCollideMask(CollideMask.allOff())
        self.ralphColNp = self.ralph.attachNewNode(self.ralphCol)
        self.ralphPusher = CollisionHandlerPusher()
        self.ralphPusher.horizontal = True

        # Note that we need to add ralph both to the pusher and to the
        # traverser; the pusher needs to know which node to push back when a
        # collision occurs!
        self.ralphPusher.addCollider(self.ralphColNp, self.ralph)
        self.cTrav.addCollider(self.ralphColNp, self.ralphPusher)

        # We will detect the height of the terrain by creating a collision
        # ray and casting it downward toward the terrain.  One ray will
        # start above ralph's head, and the other will start above the camera.
        # A ray may hit the terrain, or it may hit a rock or a tree.  If it
        # hits the terrain, we can detect the height.
        self.ralphGroundRay = CollisionRay()
        self.ralphGroundRay.setOrigin(0, 0, 9)
        self.ralphGroundRay.setDirection(0, 0, -1)
        self.ralphGroundCol = CollisionNode('ralphRay')
        self.ralphGroundCol.addSolid(self.ralphGroundRay)
        self.ralphGroundCol.setFromCollideMask(CollideMask.bit(0))
        self.ralphGroundCol.setIntoCollideMask(CollideMask.allOff())
        self.ralphGroundColNp = self.ralph.attachNewNode(self.ralphGroundCol)
        self.ralphGroundHandler = CollisionHandlerQueue()
        self.cTrav.addCollider(self.ralphGroundColNp, self.ralphGroundHandler)

        self.camGroundRay = CollisionRay()
        self.camGroundRay.setOrigin(0, 0, 9)
        self.camGroundRay.setDirection(0, 0, -1)
        self.camGroundCol = CollisionNode('camRay')
        self.camGroundCol.addSolid(self.camGroundRay)
        self.camGroundCol.setFromCollideMask(CollideMask.bit(0))
        self.camGroundCol.setIntoCollideMask(CollideMask.allOff())
        self.camGroundColNp = self.camera.attachNewNode(self.camGroundCol)
        self.camGroundHandler = CollisionHandlerQueue()
        self.cTrav.addCollider(self.camGroundColNp, self.camGroundHandler)

        # Uncomment this line to see the collision rays
        #self.ralphColNp.show()
        #self.camGroundColNp.show()

        # Uncomment this line to show a visual representation of the
        # collisions occuring
        #self.cTrav.showCollisions(render)

        # Create some lighting.  The time of day sets the colors and the
        # direction of the lights below.
        self.ambientLight = AmbientLight("ambientLight")
        self.directionalLight = DirectionalLight("directionalLight")
        render.setLight(render.attachNewNode(self.ambientLight))
        render.setLight(render.attachNewNode(self.directionalLight))

        # The Vulkan renderer has no fixed-function lighting, so ask for
        # generated shaders to have the lights take effect there.
        if self.pipe.getInterfaceName() == "Vulkan":
            render.setShaderAuto()

        # The renderer may support upscaling and ray tracing.  We check what
        # is available, so that we can disable the corresponding keys if it
        # isn't.  ShowBase has already set up the upscaler selected by the
        # "upscaler auto" setting above, if there is one.
        gsg = self.win.getGsg()
        self.upscalerName = gsg.getPreferredUpscaler()
        self.upscalerAvailable = self.upscalerName != "none"
        self.upscalerQuality = 0
        if self.upscaler is not None:
            # Ralph moves relative to the camera, so the upscaler needs to
            # know his motion in addition to that of the camera.
            self.upscaler.trackMotion(self.ralph)

        self.rtScene = None
        self.rtEnabled = False
        self.rtAvailable = gsg.getSupportsRayTracing()
        if self.rtAvailable:
            # Every GeomNode under a node marked with setRayTraced() is added
            # to the acceleration structures of the RayTracingScene, which can
            # then be passed to a shader.  The shader traces a ray from each
            # point of the terrain toward the sun to find out whether it is in
            # shadow, and darkens it if so.  Ralph is included as well, so
            # that he casts a shadow; since he is animated, the acceleration
            # structure of his mesh is refitted whenever his vertices move.
            self.environ.setRayTraced()
            self.ralph.setRayTraced()
            self.rtShader = Shader.load(Shader.SL_GLSL,
                                        vertex="shaders/rt-shadow.vert",
                                        fragment="shaders/rt-shadow.frag")

            # Gathering the geometry of the scene takes a moment, so do it
            # now rather than when the ray tracing is first switched on.
            self.rtScene = RayTracingScene(render)
            self.rtScene.applyShaderInputs(self.environ)
            self.rtEnabled = True
            self.environ.setShader(self.rtShader)

        self.frameRateCap = False

        # Light the scene for the chosen time of day.
        self.hour = self.parseTimeOfDay(
            ConfigVariableString("ralph-time-of-day", "noon").value)
        self.setTimeOfDay(self.hour)

        # Compile the shaders and upload the textures and geometry that are
        # needed to render the scene now, rather than during the first frame.
        # With model-cache-dir set, compiled shaders are also kept on disk.
        gsg.precompileShaders(render)

        self.accept("1", self.toggleUpscaler)
        self.accept("2", self.cycleUpscalerQuality)
        self.accept("3", self.toggleRayTracing)
        self.accept("4", self.toggleFrameRateCap)
        self.accept("t", self.cycleTimeOfDay)
        self.accept("[", self.stepTimeOfDay, [-0.5])
        self.accept("]", self.stepTimeOfDay, [0.5])
        self.accept("[-repeat", self.stepTimeOfDay, [-0.5])
        self.accept("]-repeat", self.stepTimeOfDay, [0.5])
        self.updateFeatureText()

    # Reads a time of day from the name of one of the TIMES_OF_DAY, or an hour.
    def parseTimeOfDay(self, value):
        for name, hour, *rest in TIMES_OF_DAY:
            if value.strip().lower() == name.lower():
                return hour
        try:
            hour = float(value)
        except ValueError:
            print("Unknown time of day '%s'; using noon." % (value))
            return 12.0
        return min(max(hour, TIMES_OF_DAY[0][1]), TIMES_OF_DAY[-1][1])

    # Moves the sun, and changes the colors of the lights and the sky, to
    # those of the given hour.  The hours in between the entries of
    # TIMES_OF_DAY are blended from the two nearest ones.
    def setTimeOfDay(self, hour):
        self.hour = hour
        for i in range(len(TIMES_OF_DAY) - 1):
            if hour <= TIMES_OF_DAY[i + 1][1]:
                break
        a, b = TIMES_OF_DAY[i], TIMES_OF_DAY[i + 1]
        t = min(max((hour - a[1]) / (b[1] - a[1]), 0.0), 1.0)

        def mix(x, y):
            return x + (y - x) * t

        def mixColor(x, y):
            return LColor(*[mix(x[k], y[k]) for k in range(3)], 1)

        azimuth = math.radians(mix(a[2], b[2]))
        elevation = math.radians(mix(a[3], b[3]))
        sunColor = mixColor(a[4], b[4])
        ambientColor = mixColor(a[5], b[5])
        skyColor = mixColor(a[6], b[6])

        # This points from the ground toward the sun.
        sunDirection = LVector3(math.cos(elevation) * math.cos(azimuth),
                                math.cos(elevation) * math.sin(azimuth),
                                math.sin(elevation))

        self.directionalLight.setDirection(-sunDirection)
        self.directionalLight.setColor(sunColor)
        self.directionalLight.setSpecularColor(sunColor)
        self.ambientLight.setColor(ambientColor)
        self.setBackgroundColor(skyColor)

        # The ray traced shadows do their own lighting, so tell the shader
        # where the sun is and what color the light has.
        self.environ.setShaderInput("sunDirection", sunDirection)
        self.environ.setShaderInput("sunColor", sunColor.getXyz())
        self.environ.setShaderInput("ambientColor", ambientColor.getXyz())
        self.updateFeatureText()

    # Jumps to the next time of day in TIMES_OF_DAY.
    def cycleTimeOfDay(self):
        for name, hour, *rest in TIMES_OF_DAY:
            if hour > self.hour + 0.01:
                self.setTimeOfDay(hour)
                return
        self.setTimeOfDay(TIMES_OF_DAY[0][1])

    # Moves the time of day by a number of hours.
    def stepTimeOfDay(self, hours):
        self.setTimeOfDay(min(max(self.hour + hours, TIMES_OF_DAY[0][1]),
                              TIMES_OF_DAY[-1][1]))

    # Enables or disables upscaling the 3-D scene.
    def toggleUpscaler(self):
        if not self.upscalerAvailable:
            return

        if self.upscaler is None:
            quality = QUALITIES[self.upscalerQuality][1]
            upscaler = Upscaler.make(self.upscalerName, quality, self.win.getGsg())
            if upscaler is None or not self.win.setUpscaler(upscaler):
                print("Failed to enable upscaling; disabling it.")
                self.upscalerAvailable = False
            else:
                upscaler.trackMotion(self.ralph)
                self.upscaler = upscaler
        else:
            self.win.clearUpscaler()
            self.upscaler = None
        self.updateFeatureText()

    # Switches to the next quality mode.
    def cycleUpscalerQuality(self):
        if not self.upscalerAvailable:
            return

        self.upscalerQuality = (self.upscalerQuality + 1) % len(QUALITIES)
        if self.upscaler is not None:
            self.upscaler.setQuality(QUALITIES[self.upscalerQuality][1])
        self.updateFeatureText()

    # Enables or disables the ray traced shadows on the terrain.
    def toggleRayTracing(self):
        if not self.rtAvailable:
            return

        self.rtEnabled = not self.rtEnabled
        if self.rtEnabled:
            self.environ.setShader(self.rtShader)
        else:
            self.environ.clearShader()
        self.updateFeatureText()

    # Limits the frame rate to 60 frames per second.
    def toggleFrameRateCap(self):
        self.frameRateCap = not self.frameRateCap
        clock = ClockObject.getGlobalClock()
        if self.frameRateCap:
            clock.setMode(ClockObject.MLimited)
            clock.setFrameRate(60)
        else:
            clock.setMode(ClockObject.MNormal)
        self.updateFeatureText()

    # Shows the state of the optional features in the instructions.
    def updateFeatureText(self):
        quality = QUALITIES[self.upscalerQuality][0]
        if not self.upscalerAvailable:
            self.inst8.text = "[1]: Upscaling (not available)"
            self.inst9.text = "[2]: Upscaling Quality (not available)"
        else:
            name = self.upscalerName.upper()
            self.inst8.text = "[1]: Upscaling (%s): %s" % (name, "On" if self.upscaler else "Off")
            self.inst9.text = "[2]: Upscaling Quality: %s" % (quality)
        if not self.rtAvailable:
            self.inst10.text = "[3]: Ray Traced Shadows (not available)"
        else:
            self.inst10.text = "[3]: Ray Traced Shadows: %s" % ("On" if self.rtEnabled else "Off")
        self.inst11.text = "[4]: Frame Rate Cap (60 fps): %s" % ("On" if self.frameRateCap else "Off")
        for name, hour, *rest in TIMES_OF_DAY:
            if abs(hour - self.hour) < 0.01:
                break
        else:
            name = "%d:%02d" % (self.hour, (self.hour % 1) * 60)
        self.inst12.text = "[T]: Time of Day ([ and ] to adjust): %s" % (name)

    # Records the state of the arrow keys
    def setKey(self, key, value):
        self.keyMap[key] = value

    # Accepts arrow keys to move either the player or the menu cursor,
    # Also deals with grid checking and collision detection
    def move(self, task):

        # Get the time that elapsed since last frame.  We multiply this with
        # the desired speed in order to find out with which distance to move
        # in order to achieve that desired speed.
        dt = base.clock.dt

        # If the camera-left key is pressed, move camera left.
        # If the camera-right key is pressed, move camera right.

        if self.keyMap["cam-left"]:
            self.camera.setX(self.camera, -20 * dt)
        if self.keyMap["cam-right"]:
            self.camera.setX(self.camera, +20 * dt)

        # If a move-key is pressed, move ralph in the specified direction.

        if self.keyMap["left"]:
            self.ralph.setH(self.ralph.getH() + 300 * dt)
        if self.keyMap["right"]:
            self.ralph.setH(self.ralph.getH() - 300 * dt)
        if self.keyMap["forward"]:
            self.ralph.setY(self.ralph, -20 * dt)
        if self.keyMap["backward"]:
            self.ralph.setY(self.ralph, +10 * dt)

        # If ralph is moving, loop the run animation.
        # If he is standing still, stop the animation.
        currentAnim = self.ralph.getCurrentAnim()

        if self.keyMap["forward"]:
            if currentAnim != "run":
                self.ralph.loop("run")
        elif self.keyMap["backward"]:
            # Play the walk animation backwards.
            if currentAnim != "walk":
                self.ralph.loop("walk")
            self.ralph.setPlayRate(-1.0, "walk")
        elif self.keyMap["left"] or self.keyMap["right"]:
            if currentAnim != "walk":
                self.ralph.loop("walk")
            self.ralph.setPlayRate(1.0, "walk")
        else:
            if currentAnim is not None:
                self.ralph.stop()
                self.ralph.pose("walk", 5)
                self.isMoving = False

        # If the camera is too far from ralph, move it closer.
        # If the camera is too close to ralph, move it farther.

        camvec = self.ralph.getPos() - self.camera.getPos()
        camvec.setZ(0)
        camdist = camvec.length()
        camvec.normalize()
        if camdist > 10.0:
            self.camera.setPos(self.camera.getPos() + camvec * (camdist - 10))
            camdist = 10.0
        if camdist < 5.0:
            self.camera.setPos(self.camera.getPos() - camvec * (5 - camdist))
            camdist = 5.0

        # Normally, we would have to call traverse() to check for collisions.
        # However, the class ShowBase that we inherit from has a task to do
        # this for us, if we assign a CollisionTraverser to self.cTrav.
        #self.cTrav.traverse(render)

        # Adjust ralph's Z coordinate.  If ralph's ray hit terrain,
        # update his Z

        entries = list(self.ralphGroundHandler.entries)
        entries.sort(key=lambda x: x.getSurfacePoint(render).getZ())

        for entry in entries:
            if entry.getIntoNode().name == "terrain":
                self.ralph.setZ(entry.getSurfacePoint(render).getZ())

        # Keep the camera at one unit above the terrain,
        # or two units above ralph, whichever is greater.

        entries = list(self.camGroundHandler.entries)
        entries.sort(key=lambda x: x.getSurfacePoint(render).getZ())

        for entry in entries:
            if entry.getIntoNode().name == "terrain":
                self.camera.setZ(entry.getSurfacePoint(render).getZ() + 1.5)
        if self.camera.getZ() < self.ralph.getZ() + 2.0:
            self.camera.setZ(self.ralph.getZ() + 2.0)

        # The camera should look in ralph's direction,
        # but it should also try to stay horizontal, so look at
        # a floater which hovers above ralph's head.
        self.camera.lookAt(self.floater)

        return task.cont


demo = RoamingRalphDemo()
demo.run()
