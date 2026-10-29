/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef PTX_TESTS_DEMO_PTX_H
#define PTX_TESTS_DEMO_PTX_H

static const char kDemoPtx[] = R"PTX(
.version 9.1
.target sm_120
.address_size 64



.visible .entry add_frog_to_image(
.param .u64 add_frog_to_image_param_0,
.param .u64 add_frog_to_image_param_1,
.param .u32 add_frog_to_image_param_2,
.param .u32 add_frog_to_image_param_3
)
{
.reg .pred %p<4>;
.reg .b32 %r<153>;
.reg .b64 %rd<56>;

ld.param.b64 %rd1, [add_frog_to_image_param_0];
ld.param.b64 %rd2, [add_frog_to_image_param_1];
ld.param.b32 %r3, [add_frog_to_image_param_2];
ld.param.b32 %r5, [add_frog_to_image_param_3];
mov.u32 %r6, %ctaid.x;
mov.u32 %r7, %ntid.x;
mov.u32 %r8, %tid.x;
mad.lo.s32 %r1, %r6, %r7, %r8;
mov.u32 %r9, %ctaid.y;
mov.u32 %r10, %ntid.y;
mov.u32 %r11, %tid.y;
mad.lo.s32 %r12, %r9, %r10, %r11;
setp.ge.u32 %p1, %r1, %r3;
setp.ge.u32 %p2, %r12, %r5;
or.pred %p3, %p1, %p2;
@%p3 bra $L__BB0_2;
cvt.rn.f32.u32 %r19, %r5;
cvt.rn.f32.u32 %r20, %r12;
div.rn.f32 %r21, %r20, %r19;
cvt.rn.f32.u32 %r22, %r3;
cvt.rn.f32.u32 %r23, %r1;
div.rn.f32 %r24, %r23, %r22;
mov.b32 %r25, 0f00000000;
tex.level.2d.v4.f32.f32 {%r26, %r27, %r28, %r29}, [%rd2, {%r24, %r21}], %r25;
add.s32 %r30, %r1, -385;
cvt.rn.f32.u32 %r31, %r30;
add.s32 %r32, %r12, -150;
cvt.rn.f32.u32 %r33, %r32;
add.f32 %r34, %r31, 0fC3400000;
add.f32 %r35, %r33, 0fC3250000;
mul.f32 %r36, %r35, %r35;
fma.rn.f32 %r37, %r34, %r34, %r36;
add.f32 %r38, %r37, 0fC4A00000;
cvt.f64.f32 %rd4, %r38;
max.f64 %rd5, %rd4, 0d0000000000000000;
min.f64 %rd6, %rd5, 0d3FF0000000000000;
mov.b64 %rd7, 0d3FF0000000000000;
sub.f64 %rd8, %rd7, %rd6;
cvt.rn.f32.f64 %r39, %rd8;
mov.b32 %r40, 0f3F800000;
sub.f32 %r41, %r40, %r39;
mul.f32 %r42, %r41, 0f00000000;
fma.rn.f32 %r43, %r39, 0f3EEB851F, %r42;
fma.rn.f32 %r44, %r39, 0f3F30A3D7, %r42;
fma.rn.f32 %r45, %r39, 0f3EA8F5C3, %r42;
fma.rn.f32 %r46, %r41, 0f00000000, %r39;
add.f32 %r47, %r31, 0fC3A00000;
fma.rn.f32 %r48, %r47, %r47, %r36;
add.f32 %r49, %r48, 0fC4A00000;
cvt.f64.f32 %rd9, %r49;
max.f64 %rd10, %rd9, 0d0000000000000000;
min.f64 %rd11, %rd10, 0d3FF0000000000000;
sub.f64 %rd12, %rd7, %rd11;
cvt.rn.f32.f64 %r50, %rd12;
sub.f32 %r51, %r40, %r50;
mul.f32 %r52, %r51, %r43;
mul.f32 %r53, %r51, %r44;
mul.f32 %r54, %r51, %r45;
fma.rn.f32 %r55, %r50, 0f3EEB851F, %r52;
fma.rn.f32 %r56, %r50, 0f3F30A3D7, %r53;
fma.rn.f32 %r57, %r50, 0f3EA8F5C3, %r54;
fma.rn.f32 %r58, %r51, %r46, %r50;
add.f32 %r59, %r31, 0fC3800000;
add.f32 %r60, %r33, 0fC3800000;
div.rn.f32 %r61, %r60, 0f3F400000;
mul.f32 %r62, %r61, %r61;
fma.rn.f32 %r63, %r59, %r59, %r62;
add.f32 %r64, %r63, 0fC6800000;
cvt.f64.f32 %rd13, %r64;
max.f64 %rd14, %rd13, 0d0000000000000000;
min.f64 %rd15, %rd14, 0d3FF0000000000000;
sub.f64 %rd16, %rd7, %rd15;
cvt.rn.f32.f64 %r65, %rd16;
sub.f32 %r66, %r40, %r65;
mul.f32 %r67, %r66, %r55;
mul.f32 %r68, %r66, %r56;
mul.f32 %r69, %r66, %r57;
fma.rn.f32 %r70, %r65, 0f3EEB851F, %r67;
fma.rn.f32 %r71, %r65, 0f3F30A3D7, %r68;
fma.rn.f32 %r72, %r65, 0f3EA8F5C3, %r69;
fma.rn.f32 %r73, %r66, %r58, %r65;
div.rn.f32 %r74, %r59, 0f3FA00000;
add.f32 %r75, %r33, 0fC3B68000;
div.rn.f32 %r76, %r75, 0f3F400000;
mul.f32 %r77, %r76, %r76;
fma.rn.f32 %r78, %r74, %r74, %r77;
add.f32 %r79, %r78, 0fC6800000;
cvt.f64.f32 %rd17, %r79;
max.f64 %rd18, %rd17, 0d0000000000000000;
min.f64 %rd19, %rd18, 0d3FF0000000000000;
sub.f64 %rd20, %rd7, %rd19;
cvt.rn.f32.f64 %r80, %rd20;
sub.f32 %r81, %r40, %r80;
mul.f32 %r82, %r81, %r70;
mul.f32 %r83, %r81, %r71;
mul.f32 %r84, %r81, %r72;
fma.rn.f32 %r85, %r80, 0f3F451EB8, %r82;
fma.rn.f32 %r86, %r80, 0f3F63D70A, %r83;
fma.rn.f32 %r87, %r80, 0f3F333333, %r84;
fma.rn.f32 %r88, %r81, %r73, %r80;
mul.f32 %r89, %r73, %r85;
mul.f32 %r90, %r73, %r86;
mul.f32 %r91, %r73, %r87;
mul.f32 %r92, %r73, %r88;
add.f32 %r93, %r37, 0fC4000000;
cvt.f64.f32 %rd21, %r93;
max.f64 %rd22, %rd21, 0d0000000000000000;
min.f64 %rd23, %rd22, 0d3FF0000000000000;
sub.f64 %rd24, %rd7, %rd23;
cvt.rn.f32.f64 %r94, %rd24;
sub.f32 %r95, %r40, %r94;
fma.rn.f32 %r96, %r95, %r89, %r94;
fma.rn.f32 %r97, %r95, %r90, %r94;
fma.rn.f32 %r98, %r95, %r91, %r94;
fma.rn.f32 %r99, %r95, %r92, %r94;
add.f32 %r100, %r48, 0fC4000000;
cvt.f64.f32 %rd25, %r100;
max.f64 %rd26, %rd25, 0d0000000000000000;
min.f64 %rd27, %rd26, 0d3FF0000000000000;
sub.f64 %rd28, %rd7, %rd27;
cvt.rn.f32.f64 %r101, %rd28;
sub.f32 %r102, %r40, %r101;
fma.rn.f32 %r103, %r102, %r96, %r101;
fma.rn.f32 %r104, %r102, %r97, %r101;
fma.rn.f32 %r105, %r102, %r98, %r101;
fma.rn.f32 %r106, %r102, %r99, %r101;
add.f32 %r107, %r37, 0fC3000000;
cvt.f64.f32 %rd29, %r107;
max.f64 %rd30, %rd29, 0d0000000000000000;
min.f64 %rd31, %rd30, 0d3FF0000000000000;
sub.f64 %rd32, %rd7, %rd31;
cvt.rn.f32.f64 %r108, %rd32;
sub.f32 %r109, %r40, %r108;
mul.f32 %r110, %r109, %r103;
mul.f32 %r111, %r109, %r104;
mul.f32 %r112, %r109, %r105;
fma.rn.f32 %r113, %r108, 0f00000000, %r110;
fma.rn.f32 %r114, %r108, 0f00000000, %r111;
fma.rn.f32 %r115, %r108, 0f00000000, %r112;
fma.rn.f32 %r116, %r109, %r106, %r108;
add.f32 %r117, %r48, 0fC3000000;
cvt.f64.f32 %rd33, %r117;
max.f64 %rd34, %rd33, 0d0000000000000000;
min.f64 %rd35, %rd34, 0d3FF0000000000000;
sub.f64 %rd36, %rd7, %rd35;
cvt.rn.f32.f64 %r118, %rd36;
sub.f32 %r119, %r40, %r118;
mul.f32 %r120, %r119, %r113;
mul.f32 %r121, %r119, %r114;
mul.f32 %r122, %r119, %r115;
fma.rn.f32 %r123, %r118, 0f00000000, %r120;
fma.rn.f32 %r124, %r118, 0f00000000, %r121;
fma.rn.f32 %r125, %r118, 0f00000000, %r122;
fma.rn.f32 %r126, %r119, %r116, %r118;
add.f32 %r127, %r31, 0fC3600000;
add.f32 %r128, %r33, 0fC3700000;
mul.f32 %r129, %r128, %r128;
fma.rn.f32 %r130, %r127, %r127, %r129;
add.f32 %r131, %r130, 0fC2800000;
cvt.f64.f32 %rd37, %r131;
max.f64 %rd38, %rd37, 0d0000000000000000;
min.f64 %rd39, %rd38, 0d3FF0000000000000;
sub.f64 %rd40, %rd7, %rd39;
cvt.rn.f32.f64 %r132, %rd40;
sub.f32 %r133, %r40, %r132;
mul.f32 %r134, %r133, %r123;
mul.f32 %r135, %r133, %r124;
mul.f32 %r136, %r133, %r125;
fma.rn.f32 %r137, %r132, 0f3EB851EC, %r134;
fma.rn.f32 %r138, %r132, 0f3F0F5C29, %r135;
fma.rn.f32 %r139, %r132, 0f3E6B851F, %r136;
fma.rn.f32 %r140, %r133, %r126, %r132;
add.f32 %r141, %r31, 0fC3900000;
fma.rn.f32 %r142, %r141, %r141, %r129;
add.f32 %r143, %r142, 0fC2800000;
cvt.f64.f32 %rd41, %r143;
max.f64 %rd42, %rd41, 0d0000000000000000;
min.f64 %rd43, %rd42, 0d3FF0000000000000;
sub.f64 %rd44, %rd7, %rd43;
cvt.rn.f32.f64 %r144, %rd44;
sub.f32 %r145, %r40, %r144;
mul.f32 %r146, %r145, %r137;
mul.f32 %r147, %r145, %r138;
mul.f32 %r148, %r145, %r139;
fma.rn.f32 %r149, %r144, 0f3EB851EC, %r146;
fma.rn.f32 %r150, %r144, 0f3F0F5C29, %r147;
fma.rn.f32 %r151, %r144, 0f3E6B851F, %r148;
fma.rn.f32 %r152, %r145, %r140, %r144;
cvt.f64.f32 %rd45, %r26;
cvt.f64.f32 %rd46, %r152;
sub.f64 %rd47, %rd7, %rd46;
cvt.f64.f32 %rd48, %r149;
fma.rn.f64 %rd49, %rd47, %rd45, %rd48;
cvt.rn.f32.f64 %r15, %rd49;
cvt.f64.f32 %rd50, %r27;
cvt.f64.f32 %rd51, %r150;
fma.rn.f64 %rd52, %rd47, %rd50, %rd51;
cvt.rn.f32.f64 %r16, %rd52;
cvt.f64.f32 %rd53, %r28;
cvt.f64.f32 %rd54, %r151;
fma.rn.f64 %rd55, %rd47, %rd53, %rd54;
cvt.rn.f32.f64 %r17, %rd55;
mov.b32 %r18, 1065353216;

sust.p.2d.v4.b32.trap [%rd1, {%r1, %r12}], {%r15, %r16, %r17, %r18};

$L__BB0_2:
ret;

}
)PTX";

#endif
