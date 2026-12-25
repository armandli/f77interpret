C     EQUIVALENCE: places, aliases and what is stored through them
      PROGRAM EQUIV
      INTEGER I, J, K(4), IOS, LAB, M
      REAL X, A(3,2), V(6)
      DOUBLE PRECISION D
      COMPLEX Z
      INTEGER*2 H(4)
      INTEGER*8 L
      LOGICAL Q
      CHARACTER*8 C, C4(2)*4, C1(8)*1
      EQUIVALENCE (X, I), (A, V), (D, K(1), L, H), (Z, Q)
      EQUIVALENCE (C, C4, C1(1))
C     constant subscripts, substrings, negative bounds
      INTEGER N(-2:2), P1, P5, N2(2,2,2), P222
      PARAMETER (M2 = 2)
      CHARACTER*10 T, U*4
      EQUIVALENCE (N(-M2), P1), (N(M2), P5), (N2(2,2,2), P222)
      EQUIVALENCE (T(4:7), U)
C     a chain over several groups
      INTEGER R1, R2(3), R3(3), R4
      EQUIVALENCE (R1, R2(2)), (R2(3), R3(1)), (R3(3), R4)
C     a DO variable, a label, IOSTAT= and an argument
      EQUIVALENCE (JJ, JK), (LAB, LB2), (IOS, IOT), (M, MM)
      X = 1.0
      PRINT *, I
      I = I + 8388608
      PRINT *, X, X + 1.0
      DO 10 J = 1, 6
   10 V(J) = J
      PRINT *, A(3,1), A(1,2)
      A(2,2) = -7.5
      PRINT *, V
      D = 1.5D0
      PRINT *, K(1), K(2), L
      H(4) = 16384
      PRINT *, D
      Z = (1.0, 2.0)
      Q = .TRUE.
      PRINT *, AIMAG(Z), Q
      C = 'ABCDEFGH'
      C4(2)(2:3) = C1(1) // 'x'
      PRINT *, C, C4(1), C1(6)
      DO 20 J = -2, 2
   20 N(J) = J * 10
      PRINT *, P1, P5
      P222 = 42
      PRINT *, N2(2,2,2)
      T = '0123456789'
      U = 'wxyz'
      PRINT *, T
      R1 = 1
      R2(3) = 2
      R3(2) = 3
      R4 = 4
      PRINT *, R2(2), R3, LOC(R4) - LOC(R2)
      DO 30 JJ = 1, 3
      PRINT *, JK
   30 CONTINUE
      PRINT *, JK
      ASSIGN 40 TO LAB
      GO TO LAB
      PRINT *, 'NOT HERE'
   40 PRINT *, 'ASSIGNED'
      OPEN (10, FILE='/nonexistent/f', STATUS='OLD', IOSTAT=IOS)
      PRINT *, IOT .GT. 0
      M = 5
      CALL ALIAS(M, MM)
      PRINT *, M
      CALL TWICE
      CALL TWICE
      END

C     no value is kept over a store through the other name
      SUBROUTINE ALIAS(I, J)
      EQUIVALENCE (K, L)
      J = I + 1
      K = 3
      L = K + 1
      K = K * 10 + L
      PRINT *, I, J, K, L
      END

      SUBROUTINE TWICE
      INTEGER COUNT, B(2)
      SAVE COUNT
      EQUIVALENCE (COUNT, B(2))
      DATA COUNT /7/
      B(2) = B(2) + 1
      PRINT *, COUNT
      END
