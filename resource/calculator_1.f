C     A CALCULATOR: reads expressions as text and computes them with a
C     stack of values and one of operators. Texts, internal files,
C     COMMON, computed GO TO and alternate returns together.
      PROGRAM CALC
      CHARACTER*40 LINES(7)
      INTEGER I
      REAL VALUE
      DATA LINES /'1 + 2 * 3', '(1 + 2) * 3', '2 ^ 3 ^ 2',
     &            '-4 + 10 / (2.5 - 0.5)', '3 * (4 + 5', '1 / (2 - 2)',
     &            '7 & 2'/
      DO 60 I = 1, 7
        CALL EVAL(LINES(I), VALUE, *20, *30, *40)
        PRINT 10, LINES(I), VALUE
10      FORMAT (1X, A24, '= ', F10.3)
        GO TO 60
20      PRINT 50, LINES(I), 'SYNTAX ERROR'
        GO TO 60
30      PRINT 50, LINES(I), 'DIVISION BY ZERO'
        GO TO 60
40      PRINT 50, LINES(I), 'UNBALANCED PARENTHESES'
50      FORMAT (1X, A24, '? ', A)
60    CONTINUE
      END
      SUBROUTINE EVAL(LINE, VALUE, *, *, *)
      CHARACTER*(*) LINE
      REAL VALUE
      CHARACTER C, OPS(50), OPCHAR*7, FIELD*20
      INTEGER POS, FIRST, NOPS, NVALS, PREC, STATUS, K
      REAL VALS(50)
      LOGICAL OPRAND
      COMMON /STACKS/ VALS, NVALS, NOPS
      COMMON /OPER/ OPS
      PARAMETER (OPCHAR = '+-*/^()')
      NVALS = 0
      NOPS = 0
      POS = 1
C     whether an operand comes next, so that '-' is a sign
      OPRAND = .TRUE.
10    IF (POS .GT. LEN(LINE)) GO TO 80
      C = LINE(POS:POS)
      IF (C .EQ. ' ') THEN
        POS = POS + 1
        GO TO 10
      END IF
      IF (INDEX('0123456789.', C) .GT. 0) THEN
        IF (.NOT. OPRAND) RETURN 1
        FIRST = POS
20      POS = POS + 1
        IF (POS .LE. LEN(LINE)) THEN
          IF (INDEX('0123456789.', LINE(POS:POS)) .GT. 0) GO TO 20
        END IF
        FIELD = LINE(FIRST:POS - 1)
        NVALS = NVALS + 1
        READ (FIELD, '(BN, F20.0)', ERR = 100) VALS(NVALS)
        OPRAND = .FALSE.
        GO TO 10
      END IF
      POS = POS + 1
      K = INDEX(OPCHAR, C)
      GO TO (30, 30, 40, 40, 40, 60, 70), K
      RETURN 1
C     a sign: 0 is the first operand
30    IF (OPRAND) THEN
        NVALS = NVALS + 1
        VALS(NVALS) = 0.0
        OPRAND = .FALSE.
      END IF
C     first do what binds as tightly, ^ groups from the right
40    IF (OPRAND) RETURN 1
50    IF (NOPS .GT. 0) THEN
        IF (PREC(OPS(NOPS)) .GT. PREC(C) .OR.
     &      PREC(OPS(NOPS)) .EQ. PREC(C) .AND. C .NE. '^') THEN
          CALL APPLY(STATUS)
          IF (STATUS .NE. 0) RETURN STATUS
          GO TO 50
        END IF
      END IF
      OPRAND = .TRUE.
60    IF (.NOT. OPRAND) RETURN 1
      NOPS = NOPS + 1
      OPS(NOPS) = C
      GO TO 10
70    IF (OPRAND) RETURN 1
      IF (NOPS .EQ. 0) RETURN 3
      IF (OPS(NOPS) .EQ. '(') THEN
        NOPS = NOPS - 1
        GO TO 10
      END IF
      CALL APPLY(STATUS)
      IF (STATUS .NE. 0) RETURN STATUS
      GO TO 70
80    IF (OPRAND) RETURN 1
90    IF (NOPS .GT. 0) THEN
        IF (OPS(NOPS) .EQ. '(') RETURN 3
        CALL APPLY(STATUS)
        IF (STATUS .NE. 0) RETURN STATUS
        GO TO 90
      END IF
      VALUE = VALS(1)
      RETURN
100   RETURN 1
      END
      INTEGER FUNCTION PREC(C)
      CHARACTER C
      PREC = (INDEX('(.+-*/^', C) + 1) / 2
      END
C     replaces two values by the result of the operator on top
      SUBROUTINE APPLY(STATUS)
      INTEGER STATUS, NVALS, NOPS
      REAL VALS(50), A, B
      CHARACTER OPS(50)
      COMMON /STACKS/ VALS, NVALS, NOPS
      COMMON /OPER/ OPS
      STATUS = 0
      A = VALS(NVALS - 1)
      B = VALS(NVALS)
      IF (OPS(NOPS) .EQ. '+') THEN
        A = A + B
      ELSE IF (OPS(NOPS) .EQ. '-') THEN
        A = A - B
      ELSE IF (OPS(NOPS) .EQ. '*') THEN
        A = A * B
      ELSE IF (OPS(NOPS) .EQ. '^') THEN
        A = A ** B
      ELSE IF (B .EQ. 0.0) THEN
        STATUS = 2
      ELSE
        A = A / B
      END IF
      NVALS = NVALS - 1
      NOPS = NOPS - 1
      VALS(NVALS) = A
      END
