C     A SMALL MACHINE: instructions packed into INTEGERs, an assembler
C     with labels, and an interpreter with a computed GO TO. Its
C     program prints factorials.
      PROGRAM VM
      INTEGER LINES, MEMORY
      PARAMETER (LINES = 15, MEMORY = 32)
      CHARACTER*16 SOURCE(LINES)
      INTEGER CODE(LINES), STACK(MEMORY), CELL(0:9), STEPS
      DATA SOURCE /'START PUSH 1', '      STORE 1', '      PUSH 1',
     &  '      STORE 2', 'LOOP  LOAD 1', '      LOAD 2', '      MUL',
     &  '      STORE 1', '      LOAD 1', '      PRINT',
     &  '      LOAD 2', '      INC 2', '      PUSH 8',
     &  '      JLT LOOP', '      HALT'/
      DATA CELL /10*0/
      CALL ASSEMB(SOURCE, LINES, CODE)
      PRINT 10, CODE
10    FORMAT (1X, 'CODE', 5Z7.4)
      CALL RUN(CODE, LINES, STACK, MEMORY, CELL, STEPS)
      PRINT *, 'STEPS', STEPS
      END
C     an instruction is 256 * its operation + its operand
      SUBROUTINE ASSEMB(SOURCE, N, CODE)
      INTEGER N, CODE(N), I, J, OPS, ARG, SPLIT
      PARAMETER (OPS = 9)
      CHARACTER*(*) SOURCE(N)
      CHARACTER*5 NAMES(OPS), OP, FIELD
      DATA NAMES /'PUSH', 'LOAD', 'STORE', 'MUL', 'INC', 'PRINT',
     &            'JLT', 'JMP', 'HALT'/
      DO 60 I = 1, N
        SPLIT = 6 + INDEX(SOURCE(I)(7:) // ' ', ' ')
        OP = SOURCE(I)(7:SPLIT - 1)
        FIELD = SOURCE(I)(SPLIT + 1:)
        ARG = 0
        IF (OP(1:1) .EQ. 'J') THEN
C         a jump: the line with that label
          DO 10 J = 1, N
10          IF (SOURCE(J)(1:5) .EQ. FIELD) ARG = J
          IF (ARG .EQ. 0) STOP 'NO SUCH LABEL'
        ELSE IF (FIELD .NE. ' ') THEN
          READ (FIELD, '(BN, I5)') ARG
        END IF
        DO 20 J = 1, OPS
20        IF (NAMES(J) .EQ. OP) GO TO 60
        STOP 'NO SUCH OPERATION'
60      CODE(I) = IOR(ISHFT(J, 8), ARG)
      END
      SUBROUTINE RUN(CODE, N, STACK, DEPTH, CELL, STEPS)
      INTEGER N, DEPTH, CODE(N), STACK(DEPTH), CELL(0:*), STEPS
      INTEGER PC, SP, ARG
      PC = 1
      SP = 0
      STEPS = 0
100   ARG = IAND(CODE(PC), 255)
      STEPS = STEPS + 1
      PC = PC + 1
      GO TO (1, 2, 3, 4, 5, 6, 7, 8, 9), ISHFT(CODE(PC - 1), -8)
      STOP 'BAD INSTRUCTION'
1     SP = SP + 1
      STACK(SP) = ARG
      GO TO 100
2     SP = SP + 1
      STACK(SP) = CELL(ARG)
      GO TO 100
3     CELL(ARG) = STACK(SP)
      SP = SP - 1
      GO TO 100
4     STACK(SP - 1) = STACK(SP - 1) * STACK(SP)
      SP = SP - 1
      GO TO 100
5     CELL(ARG) = CELL(ARG) + 1
      GO TO 100
6     PRINT *, 'OUTPUT', STACK(SP)
      SP = SP - 1
      GO TO 100
7     SP = SP - 2
      IF (STACK(SP + 1) .LT. STACK(SP + 2)) PC = ARG
      GO TO 100
8     PC = ARG
      GO TO 100
9     RETURN
      END
