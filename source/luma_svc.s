	.arch armv6k
	.arm
	.text
	.align 2
	.global lumaControlService
	.type lumaControlService, %function
lumaControlService:
	svc 0xB0
	bx lr
	.size lumaControlService, .-lumaControlService
