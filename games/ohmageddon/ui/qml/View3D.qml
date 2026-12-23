import QtQuick

// The arena, drawn by one shader (map/arena.frag.in). Give it a scene and an eye; it draws.
// The picture is made at `scale3d` of the view's size and stretched, and adapts to keep up.
Item {
    id: v
    property real eyeX: 0; property real eyeY: 6; property real eyeZ: 0
    property real yaw: 0; property real pitch: 0; property real fov: 95        // radians; fov across, degrees
    property real time: 0
    property int detail: 1
    property bool festive: false      // tree hats, fairy lights and snow: only for the eye, nobody gets bigger
    property real scale3d: 0.75
    property real itemMask: 0
    property int weapon: 0
    property vector4d hand: Qt.vector4d(0, 0, 0, 0)
    // flat numbers, four per vector: see the uniforms in the shader
    property var players: []      // 8 x [x y z yaw]
    property var looks: []        // 8 x [pitch stride colour alive]
    property var shots: []        // 16 x [x y z kind]
    property var blasts: []       // 8 x [x y z kind+age]
    property var beams: []        // 4 x [from age, to colour]

    function m(a, o, empty) {     // four vectors as the columns of a matrix
        const g = function (i) { const x = a[o + i]; return x === undefined ? (empty === undefined ? 0 : (i % 8 === 3 ? empty : 0)) : x }
        return Qt.matrix4x4(g(0), g(4), g(8), g(12), g(1), g(5), g(9), g(13), g(2), g(6), g(10), g(14), g(3), g(7), g(11), g(15))
    }
    ShaderEffect {
        id: fx
        width: Math.max(64, Math.round(v.width * v.scale3d)); height: Math.max(48, Math.round(v.height * v.scale3d))
        transformOrigin: Item.TopLeft
        scale: v.width / width
        layer.enabled: v.scale3d < 0.99; layer.smooth: true
        blending: false
        fragmentShader: "arena.frag.qsb"
        property real detail: v.detail
        property real itemMask: v.itemMask
        property real weapon: v.weapon
        property vector4d hand: v.hand
        readonly property real cp: Math.cos(v.pitch); readonly property real sp: Math.sin(v.pitch)
        readonly property real cy: Math.cos(v.yaw); readonly property real sy: Math.sin(v.yaw)
        readonly property real aspect: v.width / Math.max(1, v.height)
        property matrix4x4 cam: Qt.matrix4x4(v.eyeX, cy, -sy * sp, sy * cp,
                                             v.eyeY, 0, cp, sp,
                                             v.eyeZ, -sy, -cy * sp, cy * cp,
                                             Math.tan(v.fov * Math.PI / 360) / aspect, aspect, v.time, v.festive ? 1 : 0)
        property matrix4x4 pA: v.m(v.players, 0); property matrix4x4 pB: v.m(v.players, 16)
        property matrix4x4 qA: v.m(v.looks, 0); property matrix4x4 qB: v.m(v.looks, 16)
        property matrix4x4 sA: v.m(v.shots, 0); property matrix4x4 sB: v.m(v.shots, 16)
        property matrix4x4 sC: v.m(v.shots, 32); property matrix4x4 sD: v.m(v.shots, 48)
        property matrix4x4 eA: v.m(v.blasts, 0); property matrix4x4 eB: v.m(v.blasts, 16)
        property matrix4x4 bA: v.m(v.beams, 0, 1); property matrix4x4 bB: v.m(v.beams, 16, 1)
        onStatusChanged: if (status === ShaderEffect.Error) console.warn("arena shader: " + log)
    }
    property alias shaderStatus: fx.status
    property alias shaderLog: fx.log
}
