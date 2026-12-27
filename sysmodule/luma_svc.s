	.arch armv6k
	.arm
	.text
	.align 2
	.global tcp3dsMapProcessMemoryEx
	.type tcp3dsMapProcessMemoryEx, %function
tcp3dsMapProcessMemoryEx:
	push {r4, r5, r6}
	ldr r4, [sp, #12]
	ldr r5, [sp, #16]
	mov r6, r0
	mov r0, #0xFFFFFFF2
	svc 0xA0
	pop {r4, r5, r6}
	bx lr
	.size tcp3dsMapProcessMemoryEx, .-tcp3dsMapProcessMemoryEx

	.global tcp3dsUnmapProcessMemoryEx
	.type tcp3dsUnmapProcessMemoryEx, %function
tcp3dsUnmapProcessMemoryEx:
	svc 0xA1
	bx lr
	.size tcp3dsUnmapProcessMemoryEx, .-tcp3dsUnmapProcessMemoryEx

	.global tcp3dsControlMemoryUnsafe
	.type tcp3dsControlMemoryUnsafe, %function
tcp3dsControlMemoryUnsafe:
	push {r4}
	ldr r4, [sp, #4]
	svc 0xA3
	pop {r4}
	bx lr
	.size tcp3dsControlMemoryUnsafe, .-tcp3dsControlMemoryUnsafe
