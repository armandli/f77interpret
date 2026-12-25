C     EQUIVALENCE with COMMON: extension, other layouts in other units
      PROGRAM EQCOM
      COMMON /B/ I, X, C
      CHARACTER*4 C, E(3)
      COMMON D, J
      DOUBLE PRECISION D
      REAL V(6), W(10)
      EQUIVALENCE (X, V(2)), (C, E), (D, W)
      I = 1
      X = 2.0
      C = 'four'
      E(3) = 'last'
      V(6) = 6.5
      DO 10 K = 1, 10
   10 W(K) = K
      CALL SUB
      PRINT *, I, J, V(1), V(3) .EQ. V(3)
      PRINT *, W(3), E
      CALL ENDS
      END

      SUBROUTINE SUB
      COMMON /B/ K(2), T
      CHARACTER*12 T
      COMMON Z(3)
      COMPLEX*16 Y
      EQUIVALENCE (Z(1), F), (Z(3), IZ)
      EQUIVALENCE (K(1), KK), (KK, KL), (T(1:1), G)
      INTEGER G
      PRINT *, K, T
      PRINT *, Z, F
      KL = 77
      IZ = 5
      T(1:4) = 'FOUR'
      PRINT *, K(1), G
      END

C     blocks with initial values, one through a third name
      BLOCK DATA
      COMMON /D/ I, R, S
      CHARACTER*4 S
      EQUIVALENCE (I, K), (K, L), (S, M), (R, N)
      DATA L /5/, M /1145258561/, N /1065353216/
      END

      SUBROUTINE ENDS
      COMMON /D/ I, R, S
      CHARACTER*4 S
      PRINT *, I, R, S
      END
