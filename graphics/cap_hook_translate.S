.text
.global _ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE
.type _ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE,%function
_ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE:
  sub sp,sp,#80
  stp x0,x1,[sp,#0]
  stp x2,x3,[sp,#16]
  stp x4,x5,[sp,#32]
  stp x6,x7,[sp,#48]
  stp x8,x30,[sp,#64]
  mov x0,sp
  bl capture_translate
  mov x16,x0
  ldp x0,x1,[sp,#0]
  ldp x2,x3,[sp,#16]
  ldp x4,x5,[sp,#32]
  ldp x6,x7,[sp,#48]
  ldp x8,x30,[sp,#64]
  add sp,sp,#80
  br x16
.size _ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE, .-_ZN6Shader16TranslateProgramERKNSt6__ndk14spanIKjLm18446744073709551615EEERNS_5PoolsERNS_4InfoERNS_11RuntimeInfoERKNS_7ProfileE
