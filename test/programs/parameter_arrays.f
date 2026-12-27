C     PARAMETER arrays (ADR-064): their values, and the ways to read them
      INTEGER NP(3), NQ(0:2), M(2, 2), N0(0), NE(5:3)
      PARAMETER (NP = [4, 5, 6], N = NP(2), NQ = NP * 2 + 1)
      PARAMETER (M = RESHAPE([1, 2, 3, 4], [2, 2]), N0 = [INTEGER ::])
      PARAMETER (NE = 7)
      DIMENSION X(3), IX(2)
      PARAMETER (X = [1, 2, 3], IX = [2.9, -1.5])
      REAL*8 D(2)
      COMPLEX Z(2)
      LOGICAL L(2)
      INTEGER*2 I2(2)
      INTEGER*8 I8(2)
      PARAMETER (D = [1D0, 2D0] / 3, Z = [(1, 2), (3, 4)])
      PARAMETER (L = NP(1:2) .GT. 4, I2 = [1, -2], I8 = 5000000000_8)
      CHARACTER*4 CP(2)
      CHARACTER*(*) CQ(3)
      PARAMETER (CP = ['ab', 'xy'], CQ = ['abc', 'def', 'ghi'])
      CHARACTER*2 CC(2)
      PARAMETER (CC = CQ(2:3))
C     constants made of them
      PARAMETER (N1 = SUM(NP(2:3)), N2 = LEN(CP))
      PARAMETER (N3 = ICHAR(CP(2)(1:1)))
      PARAMETER (N4 = NP(NQ(0) - 8) + M(2, 1))
      PARAMETER (N5 = MAXLOC(NP(3:1:-1), 1))
      PARAMETER (N6 = SUM([(NP(I) * I, I = 1, 3)]), N7 = SIZE(N0))
      REAL Q(NP(1), -NP(2):M(1, 2))
      CHARACTER*(NP(3)) W
      CHARACTER*8 FP(2), FQ(2)
      PARAMETER (FP = ['(I5,    ', 'F6.2)   '], FQ = ['(I3)', '(I7)'])
      INTEGER K(6), J(4)
      REAL Y(4)
      CHARACTER*3 T(2)
      DATA K /NP(1), NP(3), 2 * NP(2), M(1, 2), NQ(2)/
      DATA (J(I), I = NP(1) - 3, NP(3) - 2) /7, 8, 9, 10/
      DATA Y /X(2), 3 * X(NP(1) - 1)/
      DATA T /CP(1), CQ(2)(2:3)/
      F(I) = NP(I) + SUM(NP) + NP(1)
      PRINT *, NP, NQ, M, N0, NE, X, IX
      PRINT *, D, Z, L, I2, I8, CP, CQ, CC
      PRINT *, N, N1, N2, N3, N4, N5, N6, N7
      PRINT *, SHAPE(Q), LBOUND(Q), UBOUND(Q), LEN(W), LBOUND(NQ)
      PRINT *, K, J, Y, T
C     subscripts known at run time only
      DO 10 I = 1, 2
        PRINT *, NP(I), NQ(I), M(I, 3 - I), X(I), D(I), Z(I), L(I)
        PRINT *, I2(I), I8(I), CP(I), CQ(I)(I:I + 1), F(I)
        PRINT FQ(I), 42
   10 CONTINUE
      PRINT FP, 7, 2.5
C     sections and expressions
      PRINT *, NP(3:1:-2), M(2, :), M(:, 1), CQ(:)(2:2), NP + NQ
      PRINT *, NP .GT. 4, SUM(NP * NQ), MATMUL(M, M), MAXLOC(NP)
      PRINT *, (NP(I), I = 3, 1, -1), NP(MINVAL(NP) - 3)
      WRITE (NP(3), '(3I4)') NP
C     nothing changes them
      CALL S(NP, 3)
      CALL S((NP), 3)
      CALL S(NP + 0, 3)
      CALL S(NP(1:3), 3)
      CALL S(NP(3:1:-1), 3)
      PRINT *, NP
      CALL E1(2)
      CALL E2(3)
      END

      SUBROUTINE S(I, N)
      INTEGER I(N)
      PRINT *, I
      END

      SUBROUTINE E1(I)
      INTEGER NP(3)
      PARAMETER (NP = [7, 8, 9])
      REAL A(NP(I)), B(SUM(NP(1:I)))
      PRINT *, SIZE(A), SIZE(B)
      ENTRY E2(I)
      PRINT *, NP(I), NP
      END
