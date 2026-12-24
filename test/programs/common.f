C     COMMON: blocks laid out differently in units, padding, lengths,
C     DO variables, bounds and lengths in COMMON
      PROGRAM MAIN
      INTEGER*1 I1
      REAL*8 D
      INTEGER*2 I2
      COMPLEX*16 Z
      CHARACTER*3 C
      COMPLEX W
      LOGICAL*8 L
      COMMON /PAD/ I1, D, I2, Z, C, R, I3, W, L
      COMMON A(3), B(2,2)
      COMMON // N
      COMMON /LOOP/ I, LAST, X
      COMMON /LOOP/ T(4)
      INTEGER F
C     a block may have the name of a variable
      COMMON /A/ K
      SAVE /PAD/, /A/
      SCALED(Q) = Q*N + X
      I1 = 1
      D = 2
      I2 = 3
      Z = (4, 5)
      C = 'abc'
      R = 6
      W = (7, 8)
      L = .TRUE.
      I3 = 9
      CALL BYTES
      DO 10 J = 1, 3
   10 A(J) = J
      B(1, 1) = 4
      B(2, 1) = 5
      B(1, 2) = 6
      B(2, 2) = 7
      N = 8
      CALL VECTOR
      PRINT *, A, B, N
C     the DO variable and its limit in COMMON
      LAST = 3
      DO 20 I = 1, LAST
   20 CALL STEP
      PRINT *, I, LAST
      DO 30 X = 1.0, 2.0, 0.5
   30 CALL SHOWX
      PRINT *, X, SCALED(2.0)
C     arguments: an array and the rest of its block
      CALL TOTAL(A, 3)
      CALL TOTAL(A, 7)
      CALL TOTAL(A(2), 6)
      CALL TOTAL(B(1, 2), 2)
      CALL TOTAL(X, 5)
      CALL WORDS(C)
      K = 1
      I = F(5)
      PRINT *, K, I
      N = 2
      CALL SHAPES
      N = 3
      CALL SHAPES
      CALL LONG
      CALL LONG
      END
      SUBROUTINE BYTES
      INTEGER*1 B(72)
      COMMON /PAD/ B
      DO 10 I = 1, 72
      IF (B(I) .NE. 0) PRINT *, I - 1, B(I)
   10 CONTINUE
      END
      SUBROUTINE VECTOR
      COMMON V(7), NUMBER
      PRINT *, V, NUMBER
      DO 10 I = 1, 7
   10 V(I) = V(I)*10
      NUMBER = NUMBER + 1
      END
      SUBROUTINE STEP
      COMMON /LOOP/ J, M
      PRINT *, J, M
      M = 1
      END
      SUBROUTINE SHOWX
      COMMON /LOOP/ JM(2), Y
      PRINT *, Y
      END
      SUBROUTINE TOTAL(V, M)
      REAL V(M)
      S = 0
      DO 10 I = 1, M
   10 S = S + V(I)
      PRINT *, S
      V(1) = V(1) + 1
      END
      SUBROUTINE WORDS(C)
      CHARACTER*(*) C
      PRINT *, C
      C(2:2) = '+'
      PRINT *, C, C(3:)
      END
      INTEGER FUNCTION F(J)
      COMMON /A/ KOUNT
      KOUNT = KOUNT + J
      F = KOUNT*2
      END
      SUBROUTINE SHAPES
      COMMON V(7), N
      REAL A(N, N)
      CHARACTER*(N) C
      C = 'wxyz'
      DO 10 I = 1, N
      DO 10 J = 1, N
   10 A(I, J) = 10*I + J
      PRINT *, C, A
      END
C     longer than elsewhere: the rest is there, and zero
      SUBROUTINE LONG
      COMMON /A/ K, MORE(5)
      PRINT *, K, MORE
      MORE(5) = 77
      END
