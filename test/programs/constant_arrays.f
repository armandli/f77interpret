C     Constant expressions with functions of arrays: PARAMETER, bounds,
C     lengths, kinds, DATA, and bounds on entry to a subprogram.
      INTEGER A(3, 4), B(4, 3), V(5)
      LOGICAL L(4)
      CHARACTER*5 C(4)
      REAL W(0:6)
      PARAMETER (N1 = SUM(SHAPE(A)), N2 = PRODUCT(SHAPE(A)))
      PARAMETER (N3 = MAXVAL(UBOUND(A)), N4 = COUNT(SHAPE(A) .GT. 3))
      PARAMETER (N5 = DOT_PRODUCT(SHAPE(A), SHAPE(B)))
      PARAMETER (N6 = SIZE(TRANSPOSE(A), 1), N7 = SIZE(MATMUL(A, B)))
      PARAMETER (N8 = SIZE(A(1:3, 1)), N9 = UBOUND(A(:, 2:), 2))
      PARAMETER (M1 = SIZE(A + 1), M2 = SIZE(RESHAPE(A, SHAPE(B)), 1))
      PARAMETER (M3 = SUM(SHAPE(A), SHAPE(A) .GT. 3))
      PARAMETER (M4 = MAXLOC(SHAPE(A), 1), M5 = SUM(LBOUND(W + 1)))
      PARAMETER (M6 = SIZE(PACK(SHAPE(A), SHAPE(A) .GT. 3)))
      PARAMETER (M7 = SIZE(SPREAD(V, 1, N1)), M8 = LEN(C // 'XY'))
      PARAMETER (R1 = SUM(SHAPE(A) / 2.0), R2 = NORM2(REAL(SHAPE(A))))
      LOGICAL L1, L2, L3
      PARAMETER (L1 = IS_CONTIGUOUS(A), L2 = IS_CONTIGUOUS(A(1, :)))
      PARAMETER (L3 = ALL(SHAPE(A) .EQ. SHAPE(TRANSPOSE(B))))
      CHARACTER*(*) T
      PARAMETER (T = REPEAT('AB', COUNT(SHAPE(A) .GT. 2)))
      INTEGER D(SUM(SHAPE(A))), E(MINVAL(LBOUND(W)):SIZE(A * 2, 2))
      CHARACTER*(SUM(SHAPE(A))) F
      DATA D /N1 * 3/, (V(I), I = 1, SIZE(SHAPE(A))) /4, 5/
      DATA V(SUM(SHAPE(A)) - 2) /9/
      EQUIVALENCE (E(SIZE(SHAPE(A))), K)
      PRINT *, N1, N2, N3, N4, N5, N6, N7, N8, N9
      PRINT *, M1, M2, M3, M4, M5, M6, M7, M8
      PRINT *, R1, R2, L1, L2, L3, T
      PRINT *, SIZE(D), LBOUND(E), UBOUND(E), LEN(F)
      E(2) = 77
      PRINT *, D, V(1), V(2), V(5), K
      PRINT *, KIND(INT(1, KIND=SIZE(SHAPE(A)) * 4))
      A = 1
      CALL S(A, 3)
      CALL S(A, 2)
      END

      SUBROUTINE S(A, N)
      INTEGER A(N, 4)
      INTEGER D(SUM(SHAPE(A))), E(SIZE(TRANSPOSE(A), 2):SIZE(A + 1))
      INTEGER F(SIZE(D(2:)), COUNT(SHAPE(A) .GT. 2))
      INTEGER G(SUM(A(:, 1)) + SIZE(PACK(A, A .GT. 0)))
      INTEGER H(SUM(SHAPE(A), N .EQ. 3))
      CHARACTER*(DOT_PRODUCT(SHAPE(A), SHAPE(A))) C
      INTEGER P(SUM(SHAPE(A(:, 2:)))), Q(SUM(SHAPE(A(:, 1))))
      INTEGER R(SUM(SHAPE(TRANSPOSE(A(1:N, 2:)))))
      INTEGER X(SUM(SHAPE(A(1:N, :))))
      INTEGER T(NINT(SUM(SHAPE(A(:, 2:))) * 1.5))
      INTEGER U(COUNT(SHAPE(A(:, 2:)) .GT. 2),
     1          MAXLOC(SHAPE(A(:, 2:)), 1))
      INTEGER V(INT(NORM2(REAL(SHAPE(A(:, 2:))))))
      INTEGER W(SUM(RESHAPE(SHAPE(A(:, 2:)), SHAPE(SHAPE(A)))))
      PARAMETER (K = UBOUND(A + 1, 2) + SIZE(A(1:2, :), 2))
      PRINT *, SIZE(D), LBOUND(E), UBOUND(E), SHAPE(F), SIZE(G), SIZE(H)
      C = 'X'
      PRINT *, LEN(C), K
      PRINT *, SIZE(P), SIZE(Q), SIZE(R), SIZE(T), SHAPE(U), SIZE(V),
     1         SIZE(W), SIZE(X)
      END
