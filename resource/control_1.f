C     CONTROL FLOW: all forms of IF, GO TO and DO, CONTINUE and STOP
      PROGRAM CONTRL
      INTEGER I, J, K, N, NEXT, TOTAL
      REAL X
C     block IF
      DO 10 I = -1, 1
        IF (I .LT. 0) THEN
          PRINT *, I, ' IS NEGATIVE'
        ELSE IF (I .EQ. 0) THEN
          PRINT *, I, ' IS ZERO'
        ELSE
          PRINT *, I, ' IS POSITIVE'
        END IF
10    CONTINUE
C     arithmetic IF: three labels, for less than, equal to, more than 0
      DO 50 I = -1, 1
        IF (I) 20, 30, 40
20      PRINT *, 'BRANCH <0'
        GO TO 50
30      PRINT *, 'BRANCH =0'
        GO TO 50
40      PRINT *, 'BRANCH >0'
50    CONTINUE
C     computed GO TO: out of range goes on with the next statement
      DO 100 I = 0, 4
        GO TO (60, 70, 80), I
        PRINT *, 'NO LABEL FOR', I
        GO TO 100
60      PRINT *, 'FIRST'
        GO TO 100
70      PRINT *, 'SECOND'
        GO TO 100
80      PRINT *, 'THIRD'
100   CONTINUE
C     ASSIGN and assigned GO TO: a subroutine within a program unit
      K = 3
      ASSIGN 110 TO NEXT
      GO TO 200
110   K = 4
      ASSIGN 120 TO NEXT
      GO TO 200
120   CONTINUE
C     DO loops: a step, a backward one, none at all, a REAL variable
      PRINT *, 'STEP 3  ', (I, I = 1, 10, 3)
      DO 130 I = 5, 1, -2
130     PRINT *, 'BACKWARD', I
      DO 140 I = 2, 1
140     PRINT *, 'NEVER PRINTED'
      PRINT *, 'I AFTER A LOOP WITHOUT TRIPS', I
      DO 150 X = 0.0, 1.0, 0.25
150     PRINT *, 'REAL    ', X
C     nested loops that share their last statement
      TOTAL = 0
      DO 160 I = 1, 4
      DO 160 J = I, 4
        IF (MOD(I + J, 2) .EQ. 0) GO TO 160
        TOTAL = TOTAL + I * J
160   CONTINUE
      PRINT *, 'TOTAL   ', TOTAL
C     DO WHILE and END DO, extensions: the Collatz sequence of 27
      N = 27
      K = 0
      DO WHILE (N .NE. 1)
        IF (MOD(N, 2) .EQ. 0) THEN
          N = N / 2
        ELSE
          N = 3 * N + 1
        END IF
        K = K + 1
      END DO
      PRINT *, 'COLLATZ ', K
      STOP
200   PRINT *, 'SQUARE  ', K * K
      GO TO NEXT, (110, 120)
      END
