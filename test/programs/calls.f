C     Units in any order, RETURN, function results, arguments by
C     reference and by value, procedures as arguments
      INTEGER FUNCTION FACT(N)
      FACT = 1
      DO 10 I = 2, N
   10 FACT = FACT * I
      END
      PROGRAM CALLS
      INTEGER FACT, SQ, A(5)
      REAL*8 HALF
      COMPLEX TURN, Z
      LOGICAL ODD
      EXTERNAL SQ, SHOW, FACT
      INTEGER*2 I2
      INTEGER*8 I8
      REAL*8 D
      PRINT *, FACT(5), HALF(3), ODD(3), ODD(4), TURN((1.0, 2.0))
C     variables are passed by reference, expressions by value
      I = 1
      A(2) = 7
      CALL BUMP(I, A(I + 1), 10)
      PRINT *, I, A(2)
      CALL BUMP((I), A(2), I + 1)
      PRINT *, I, A(2)
C     references within the arguments of others
      I = 3
      PRINT *, SQ(SQ(SQ(2))), SQ(I + 1) + SQ(I), SQ(SQ(I) - SQ(I - 1))
C     procedures passed on
      CALL TWICE(SQ, SHOW, 3)
      CALL TWICE(FACT, SHOW, 3)
      CALL FIRST(3, J)
      CALL FIRST(30, K)
      PRINT *, J, K
      Z = TURN(TURN((3.0, 4.0)))
      PRINT *, Z
C     more arguments than the subroutine has
      CALL SHOW(5, 6)
      CALL COUNTS(I2, I8, D, R, I)
      PRINT *, I2, I8, D, R, I
C     locals keep their values
      DO 20 I = 1, 3
   20 CALL TICK
      CALL HALT(2)
      CALL HALT(3)
      PRINT *, 'not reached'
      END
      SUBROUTINE BUMP(I, J, K)
      I = I + K
      J = J + I
      END
      REAL*8 FUNCTION HALF(N)
      HALF = N
      HALF = HALF / 2
      RETURN
      END
      FUNCTION ODD(I)
      LOGICAL ODD
      ODD = .TRUE.
      IF (I - I / 2 * 2 .EQ. 1) RETURN
      ODD = .FALSE.
      END
      COMPLEX FUNCTION TURN(Z)
      COMPLEX Z
      TURN = Z * (0.0, 1.0)
      END
      INTEGER FUNCTION SQ(N)
      SQ = N * N
      END
      SUBROUTINE TWICE(F, S, N)
      EXTERNAL F, S
      INTEGER F
      CALL AGAIN(F, S, N)
      CALL S(F(N))
      END
      SUBROUTINE AGAIN(G, T, N)
      EXTERNAL T
      INTEGER G
      CALL T(G(G(N)))
      END
      SUBROUTINE SHOW(N)
      PRINT *, 'show', N
      END
C     leaves a loop by RETURN
      SUBROUTINE FIRST(N, I)
      DO 10 I = 1, 10
      IF (I * I .GT. N) RETURN
   10 CONTINUE
      I = -1
      END
C     dummy arguments as DO variables
      SUBROUTINE COUNTS(I2, I8, D, R, I)
      INTEGER*2 I2
      INTEGER*8 I8
      REAL*8 D
      DO 10 I2 = 1, 2
      DO 10 I8 = 5, 1, -2
      DO 10 D = 0D0, 1D0, 0.5D0
   10 PRINT *, I2, I8, D
      DO 20 R = 1, 2, .25
      IF (R .GT. 1.5) GO TO 30
   20 PRINT *, R
   30 DO 40 I = 1, 0
   40 PRINT *, 'never'
      END
      SUBROUTINE TICK
      SAVE N
      N = N + 1
      PRINT *, 'tick', N
      END
      SUBROUTINE HALT(N)
      IF (N .EQ. 3) STOP
      PRINT *, 'going on'
      END
