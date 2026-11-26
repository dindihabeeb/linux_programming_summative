; =====================================================================
; sensor.asm - Sensor data validation and statistics
;
; Reads a text file with one sensor measurement per line, decides for
; each line (record) whether it holds a valid measurement (an integer
; from 0 to 100), and prints: total records, valid and invalid counts,
; sum, minimum and maximum of the valid measurements.
;
; Assembler / environment: NASM, x86-64, GNU/Linux. No C library: the
; program talks to the kernel directly with the `syscall` instruction.
;
;   nasm -f elf64 -g -F dwarf sensor.asm -o sensor.o
;   ld -o sensor sensor.o
;   ./sensor                    reads sensor_readings.txt
;   ./sensor other_file.txt     reads another file (used by the tests)
;
; Linux x86-64 system call convention: the call number goes in rax, the
; arguments in rdi, rsi, rdx. The result comes back in rax; a negative
; result (-4095..-1) is an error code (-errno). The kernel overwrites
; rcx and r11, so they are never used to keep values across a syscall.
;
; Register plan while the file is traversed:
;   rbx  pointer to the next character in the buffer
;   rbp  pointer just past the last valid byte in the buffer
;   r12  value of the number being read on the current line
;   r13  parser state for the current line (ST_BEFORE/NUMBER/AFTER)
;   r14  flags for the current line (F_BAD, F_NEG, F_DIGIT, F_CR)
;   r15  number of characters seen on the current line
; The counters and statistics live in memory (.bss), see below.
; =====================================================================

default rel

%define SYS_READ	0
%define SYS_WRITE	1
%define SYS_OPEN	2
%define SYS_CLOSE	3
%define SYS_EXIT	60

%define O_RDONLY	0
%define STDOUT		1
%define STDERR		2

%define BUF_SIZE	4096	; bytes read from the file at a time
%define MAX_VALID	100	; valid measurements are 0 .. 100
%define CAP		1000	; stop growing a number above this (overflow guard)

; Parser states for one line
%define ST_BEFORE	0	; only spaces/tabs seen so far
%define ST_NUMBER	1	; inside the number (sign and/or digits)
%define ST_AFTER	2	; spaces/tabs after the number

; Flag bits for one line (kept in r14)
%define F_BAD		1	; a character that cannot be part of a number
%define F_NEG		2	; the number has a leading '-'
%define F_DIGIT		4	; at least one digit was seen
%define F_CR		8	; the previous character was '\r'

section .data
	default_name	db "sensor_readings.txt", 0
	lbl_total	db "Total records: ", 0
	lbl_valid	db "Valid measurements: ", 0
	lbl_invalid	db "Invalid measurements: ", 0
	lbl_sum		db "Sum of valid measurements: ", 0
	lbl_min		db "Minimum measurement: ", 0
	lbl_max		db "Maximum measurement: ", 0
	str_none	db "N/A (no valid measurements)", 0
	str_newline	db 10, 0
	err_open	db "Error: cannot open ", 0
	err_read	db "Error: cannot read ", 0
	err_close	db "Error: cannot close ", 0
	err_errno	db " (errno ", 0
	err_end		db ")", 10, 0

section .bss
	buffer		resb BUF_SIZE	; file data, refilled chunk by chunk
	numbuf		resb 24		; digits of a number being printed
	filename	resq 1		; pointer to the file name
	fd		resq 1		; file descriptor returned by open
	total		resq 1		; every record (line)
	valid		resq 1		; records holding 0..100
	invalid		resq 1		; all other records
	sum		resq 1		; sum of the valid measurements
	min		resq 1		; smallest valid measurement
	max		resq 1		; largest valid measurement

section .text
	global _start

; ---------------------------------------------------------------------
; _start - program entry point
;
; At entry the kernel has put argc at [rsp] and the argv pointers after
; it: argv[0] at [rsp+8], argv[1] at [rsp+16].
; ---------------------------------------------------------------------
_start:
	lea	rdi, [default_name]	; file name: argv[1] if given,
	cmp	qword [rsp], 2		; otherwise sensor_readings.txt
	jb	.open
	mov	rdi, [rsp + 16]
.open:
	mov	[filename], rdi

	; ---- File opening: fd = open(filename, O_RDONLY) ----------------
	mov	eax, SYS_OPEN		; rdi already holds the file name
	mov	esi, O_RDONLY
	xor	edx, edx		; mode is unused when not creating
	syscall
	test	rax, rax		; negative result = open failed
	js	open_failed
	mov	[fd], rax

	; The .bss section is zero-filled by the loader, so all counters
	; start at 0. The per-line registers start empty too.
	xor	r12d, r12d
	xor	r13d, r13d
	xor	r14d, r14d
	xor	r15d, r15d

; ---------------------------------------------------------------------
; Outer loop: read the next chunk of the file into the buffer.
; read() returns the number of bytes read, 0 at end of file, or a
; negative error. The parser state lives in registers, not in the
; buffer, so a line split between two chunks is still read correctly.
; ---------------------------------------------------------------------
read_chunk:
	mov	eax, SYS_READ
	mov	rdi, [fd]
	lea	rsi, [buffer]
	mov	edx, BUF_SIZE
	syscall
	test	rax, rax
	js	read_failed		; < 0: read error
	jz	end_of_file		; = 0: nothing left
	lea	rbx, [buffer]		; rbx = first byte of the chunk
	lea	rbp, [rbx + rax]	; rbp = one past the last byte

; ---------------------------------------------------------------------
; Inner loop: traverse the chunk one character at a time.
; Each character either ends the record ('\n') or updates the state of
; the current record. Line boundaries:
;   LF ('\n', 10) ends a record. A CR ('\r', 13) is accepted only when
;   it is immediately followed by LF, so "25\r\n" (Windows CRLF) is the
;   same as "25\n" (Unix LF). A CR followed by anything else makes the
;   record invalid.
; ---------------------------------------------------------------------
next_char:
	cmp	rbx, rbp		; end of this chunk?
	jae	read_chunk		; yes: read the next one
	movzx	eax, byte [rbx]		; al = character, rest of rax = 0
	inc	rbx

	cmp	al, 10			; '\n': the record is complete
	je	end_of_line

	inc	r15			; one more character on this line
	test	r14, F_CR		; a '\r' not followed by '\n'
	jz	.classify
	or	r14, F_BAD		; e.g. "2\r5" -> invalid
	and	r14, ~F_CR
.classify:
	cmp	al, 13			; '\r': remember it, decide on next char
	je	.carriage_return
	cmp	al, ' '
	je	.blank
	cmp	al, 9			; tab
	je	.blank
	cmp	al, '-'
	je	.minus
	cmp	al, '+'
	je	.plus

	; ---- Digit test: '0'..'9' is 48..57 -----------------------------
	; After subtracting '0', a digit is 0..9. Anything below '0' wraps
	; around to a large unsigned value, so one unsigned compare (ja)
	; rejects both "below '0'" and "above '9'".
	sub	al, '0'
	cmp	al, 9
	ja	.bad_char		; letter, '.', etc. -> invalid

	cmp	r13, ST_AFTER		; digit after a space ("2 5") -> invalid
	je	.bad_char
	mov	r13, ST_NUMBER
	or	r14, F_DIGIT

	; ---- Text to integer: value = value * 10 + digit ---------------
	; "42" -> 0*10+4 = 4 -> 4*10+2 = 42. Once the value is above CAP
	; it is already out of range; it stops growing so that a very long
	; digit string cannot overflow the 64-bit register.
	cmp	r12, CAP
	ja	next_char
	imul	r12, r12, 10
	add	r12, rax		; rax = digit 0..9 (upper bits are 0)
	jmp	next_char

.carriage_return:
	or	r14, F_CR
	jmp	next_char

.blank:					; spaces around a number are allowed
	cmp	r13, ST_NUMBER
	jne	next_char
	mov	r13, ST_AFTER		; the number is finished
	jmp	next_char

.minus:					; a sign is allowed only before the
	cmp	r13, ST_BEFORE		; number: "-5" yes, "5-" or "--5" no
	jne	.bad_char
	or	r14, F_NEG
	mov	r13, ST_NUMBER
	jmp	next_char

.plus:
	cmp	r13, ST_BEFORE
	jne	.bad_char
	mov	r13, ST_NUMBER
	jmp	next_char

.bad_char:
	or	r14, F_BAD
	jmp	next_char

end_of_line:
	call	finish_record
	jmp	next_char

; ---------------------------------------------------------------------
; End of file. If the last line has no '\n' it is still a record, so
; it is finished here. A file ending with '\n' has r15 = 0 here and no
; extra record is counted.
; ---------------------------------------------------------------------
end_of_file:
	test	r15, r15
	jz	.close
	call	finish_record

	; ---- Close the file: close(fd) ----------------------------------
.close:
	mov	eax, SYS_CLOSE
	mov	rdi, [fd]
	syscall
	test	rax, rax
	js	close_failed

	call	print_results

	mov	eax, SYS_EXIT		; exit(0)
	xor	edi, edi
	syscall

; ---------------------------------------------------------------------
; finish_record - classifies the record held in r12..r15, updates the
; counters and statistics in memory, and clears r12..r15 for the next
; line.
;
; A record is valid when: no bad character (F_BAD clear), at least one
; digit (so an empty line, a line of spaces or a lone sign is invalid),
; value <= 100, and not negative ("-0" is 0 and is accepted; "-5" is not).
;
; Statistics:  sum += value
;              first valid value: min = max = value
;              later values:      if value < min, min = value
;                                 if value > max, max = value
; ---------------------------------------------------------------------
finish_record:
	inc	qword [total]
	test	r14, F_BAD
	jnz	.invalid
	test	r14, F_DIGIT
	jz	.invalid		; empty or no digits
	cmp	r12, MAX_VALID
	ja	.invalid		; above 100 (unsigned compare)
	test	r14, F_NEG
	jz	.valid
	test	r12, r12
	jnz	.invalid		; negative: below 0

.valid:
	inc	qword [valid]
	add	[sum], r12
	cmp	qword [valid], 1	; first valid measurement?
	jne	.compare
	mov	[min], r12
	mov	[max], r12
	jmp	.reset
.compare:
	cmp	r12, [min]
	jae	.check_max
	mov	[min], r12		; new minimum
.check_max:
	cmp	r12, [max]
	jbe	.reset
	mov	[max], r12		; new maximum
	jmp	.reset

.invalid:
	inc	qword [invalid]

.reset:
	xor	r12d, r12d
	xor	r13d, r13d
	xor	r14d, r14d
	xor	r15d, r15d
	ret

; ---------------------------------------------------------------------
; print_results - prints the six result lines. When there is no valid
; measurement, min and max do not exist and "N/A" is printed instead.
; ---------------------------------------------------------------------
print_results:
	lea	rsi, [lbl_total]
	mov	rax, [total]
	call	print_stat
	lea	rsi, [lbl_valid]
	mov	rax, [valid]
	call	print_stat
	lea	rsi, [lbl_invalid]
	mov	rax, [invalid]
	call	print_stat
	lea	rsi, [lbl_sum]
	mov	rax, [sum]
	call	print_stat

	cmp	qword [valid], 0
	je	.no_valid
	lea	rsi, [lbl_min]
	mov	rax, [min]
	call	print_stat
	lea	rsi, [lbl_max]
	mov	rax, [max]
	call	print_stat
	ret
.no_valid:
	lea	rsi, [lbl_min]
	call	print_na
	lea	rsi, [lbl_max]
	call	print_na
	ret

; print_na - prints label (rsi), "N/A (...)" and a newline
print_na:
	mov	edi, STDOUT
	call	print_str
	lea	rsi, [str_none]
	call	print_str
	lea	rsi, [str_newline]
	call	print_str
	ret

; print_stat - prints label (rsi), the number in rax and a newline
print_stat:
	push	rax			; print_str changes rax
	mov	edi, STDOUT
	call	print_str
	pop	rax
	call	print_num
	lea	rsi, [str_newline]
	call	print_str
	ret

; ---------------------------------------------------------------------
; print_str - writes a zero-terminated string
;   rdi = file descriptor, rsi = string. rdi is preserved.
; The length is found by scanning for the 0 byte, then one write().
; ---------------------------------------------------------------------
print_str:
	xor	edx, edx
.length:
	cmp	byte [rsi + rdx], 0
	je	.write
	inc	rdx
	jmp	.length
.write:
	mov	eax, SYS_WRITE
	syscall
	ret

; ---------------------------------------------------------------------
; print_num - writes the unsigned number in rax in decimal
;   rdi = file descriptor (preserved)
; Integer to text: divide by 10 repeatedly. Each remainder is the next
; digit from the right, so the digits are stored from the end of numbuf
; backwards. 70 -> 70/10 = 7 rem 0 -> 7/10 = 0 rem 7 -> "70".
; ---------------------------------------------------------------------
print_num:
	lea	rsi, [numbuf + 24]	; one past the end of numbuf
	mov	r8, rsi
	mov	ecx, 10
.digit:
	xor	edx, edx		; div divides rdx:rax by rcx
	div	rcx			; rax = quotient, rdx = remainder
	add	dl, '0'
	dec	rsi
	mov	[rsi], dl
	test	rax, rax
	jnz	.digit
	mov	rdx, r8			; length = end - first digit
	sub	rdx, rsi
	mov	eax, SYS_WRITE
	syscall
	ret

; ---------------------------------------------------------------------
; Error handling. The message, the file name and the errno value
; (the negated syscall result) go to stderr, then exit(1).
; ---------------------------------------------------------------------
open_failed:
	lea	rsi, [err_open]
	jmp	report_error

read_failed:
	push	rax			; keep the error code
	mov	eax, SYS_CLOSE		; release the descriptor first
	mov	rdi, [fd]
	syscall
	pop	rax
	lea	rsi, [err_read]
	jmp	report_error

close_failed:
	lea	rsi, [err_close]

report_error:				; rsi = message, rax = -errno
	neg	rax
	push	rax
	mov	edi, STDERR
	call	print_str
	mov	rsi, [filename]
	call	print_str
	lea	rsi, [err_errno]
	call	print_str
	pop	rax
	call	print_num
	lea	rsi, [err_end]
	call	print_str
	mov	eax, SYS_EXIT		; exit(1)
	mov	edi, 1
	syscall
