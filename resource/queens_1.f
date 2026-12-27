C     EIGHT QUEENS: a search that goes back without recursion, LOGICAL
C     arrays with bounds that fit the diagonals, output by implied DO
      PROGRAM QUEENS
      INTEGER N
      PARAMETER (N = 8)
      INTEGER ROW(N), COL, R, FOUND
      LOGICAL INROW(N), UP(2:2 * N), DOWN(1 - N:N - 1), FREE
      CHARACTER BOARD(N, N)
      DATA INROW, UP, DOWN /N*.FALSE., 15*.FALSE., 15*.FALSE./
      DATA FOUND /0/, BOARD /64*'.'/
      FREE(R, COL) = .NOT. (INROW(R) .OR. UP(R + COL) .OR.
     &                      DOWN(R - COL))
      COL = 1
      ROW(1) = 0
C     the next free row in this column
10    ROW(COL) = ROW(COL) + 1
      IF (ROW(COL) .GT. N) GO TO 30
      IF (.NOT. FREE(ROW(COL), COL)) GO TO 10
      IF (COL .EQ. N) THEN
        FOUND = FOUND + 1
        IF (FOUND .EQ. 1) CALL DRAW(BOARD, ROW, N)
        GO TO 10
      END IF
      CALL PLACE(.TRUE., ROW(COL), COL, N, INROW, UP, DOWN)
      COL = COL + 1
      ROW(COL) = 0
      GO TO 10
C     none is left: take back the queen of the column before
30    COL = COL - 1
      IF (COL .GT. 0) THEN
        CALL PLACE(.FALSE., ROW(COL), COL, N, INROW, UP, DOWN)
        GO TO 10
      END IF
      PRINT 40, N, FOUND
40    FORMAT (1X, I2, ' QUEENS HAVE', I3, ' SOLUTIONS')
      END
      SUBROUTINE PLACE(STATE, R, C, N, INROW, UP, DOWN)
      INTEGER R, C, N
      LOGICAL STATE, INROW(N), UP(2:*), DOWN(1 - N:*)
      INROW(R) = STATE
      UP(R + C) = STATE
      DOWN(R - C) = STATE
      END
      SUBROUTINE DRAW(BOARD, ROW, N)
      INTEGER N, ROW(N), I, J
      CHARACTER BOARD(N, N)
      DO 10 J = 1, N
10      BOARD(ROW(J), J) = 'Q'
      PRINT 20, ((BOARD(I, J), J = 1, N), I = 1, N)
20    FORMAT (8(1X, A1))
      END
