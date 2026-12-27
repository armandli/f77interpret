C     Array constructors in constant expressions: PARAMETER, bounds,
C     lengths, kinds, DATA, and bounds on entry to a subprogram.
      INTEGER A(3, 4), V(5)
      REAL Q(SIZE([1, 2, 3])), R(SUM([1, 1]):MAXVAL([4, 9, 2]))
      PARAMETER (N1 = SUM([4, 5, 6]), N2 = SUM([(I, I = 1, 100)]))
      PARAMETER (N3 = SUM((/ ((I * J, I = 1, J), J = 1, 4) /)))
      PARAMETER (N4 = SIZE([(I, I = 1, 65535)]))
      PARAMETER (N5 = DOT_PRODUCT([1, 2, 3], [(N1 - I, I = 3, 1, -1)]))
      PARAMETER (N6 = COUNT([(MOD(I, 3) .EQ. 0, I = 1, N1)]))
      PARAMETER (N7 = SUM([SHAPE(A), 1, [2, 3]]))
      PARAMETER (N8 = SIZE([INTEGER ::]))
      PARAMETER (N9 = MAXLOC([3, 9, 2], 1), M1 = LEN(['ab', 'cd']))
      PARAMETER (M2 = SUM(RESHAPE([1, 2, 3, 4], [2, 2])))
      PARAMETER (M3 = SIZE([(I, I = 1, 70000)]))
      PARAMETER (M4 = SUM([(K, K = 1, N7)]) + N7)
      PARAMETER (R1 = SUM([1.5, 2.5]) / 2)
      PARAMETER (R2 = SUM([(0.5 * K, K = 1, 3)]))
      INTEGER*8 K8
      PARAMETER (K8 = SUM([INTEGER(8) :: 3000000000_8, 1]))
      COMPLEX Z
      PARAMETER (Z = SUM([(1.0, 2.0), (3.0, -1.0)]))
      LOGICAL L1, L2
      PARAMETER (L1 = ANY([1, 2] .GT. 1), L2 = ALL([.TRUE., .FALSE.]))
      CHARACTER*(*) C
      PARAMETER (C = REPEAT('ab', SUM([1, 2])) // MAXVAL(['cd', 'xy']))
      CHARACTER*(SUM([2, 3])) D
      DATA V(SUM([1, 1])) /9/, (V(K), K = 3, SIZE([1, 2, 3, 4])) /2 * 8/
      PRINT *, SIZE(Q), LBOUND(R), UBOUND(R), LEN(D)
      PRINT *, N1, N2, N3, N4, N5, N6, N7, N8, N9
      PRINT *, M1, M2, M3, M4, R1, R2, K8, Z
      PRINT *, L1, L2, C
      PRINT *, V(2), V(3), V(4)
      PRINT *, KIND(INT(1, SUM([4, 4]))), REAL(1, MAXVAL([4, 8])) / 3
      CALL S(3)
      CALL S(2)
      END

      SUBROUTINE S(N)
      REAL X(SUM([N, 1])), Y(SUM([(J, J = 1, N)]))
      REAL W(SIZE([(J, J = 1, N)]))
      CHARACTER*(MAXVAL([1, N, 2])) C
      C = 'abcdef'
      PRINT *, SIZE(X), SIZE(Y), SIZE(W), LEN(C), C
      END
