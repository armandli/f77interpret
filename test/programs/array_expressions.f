C     Expressions of whole arrays (ADR-059): every type and operator,
C     any rank, scalars, elemental functions, items of output lists.
      PROGRAM ARREXP
      INTEGER IA(4), IB(4), M(2,3), N(0:1,3), CALLS, COUNTS
      CHARACTER*1 G
      COMMON /LETTER/ COUNTS
      INTEGER*1 I1(4)
      INTEGER*2 I2(4)
      INTEGER*8 I8(4)
      REAL A(4), B(-1:2), X, F
      REAL*8 D(4)
      COMPLEX Z(2)
      COMPLEX*16 W(2)
      LOGICAL L(4), LM(2,3)
      LOGICAL*1 L1(4)
      CHARACTER*3 C(3), E(3)
      CHARACTER*40 LINE
      COMMON /ALL/ A, CALLS
      COMMON /CHR/ C
      DATA IA /3, -1, 4, 1/, IB /5, 9, -2, 6/, M /1, 2, 3, 4, 5, 6/
      DATA N /6*2/, I1 /127, -128, 3, 0/, I2 /32767, 1, -5, 7/
      DATA I8 /4294967296_8, 2, 3, -4/, B /0.5, 2.0, -3.0, 8.0/
      DATA D /0.1D0, 0.2D0, -0.3D0, 1D2/, Z /(1.0,2.0), (0.5,-1.0)/
      DATA W /(1D0,1D0), (-2D0,0.5D0)/, L /.TRUE., 2*.FALSE., .TRUE./
      DATA L1 /.TRUE., .TRUE., 2*.FALSE./, E /'xyz', 'a', 'bcd'/
      CALLS = 0
      DO 1 I = 1, 4
    1 A(I) = I
      C(1) = 'abc'
      C(2) = 'b'
      C(3) = 'cd'
      PRINT *, IA + IB, IA - 1, 2*IB, IA/2, IA**2
      PRINT *, M + N, M*(N - M)
      PRINT *, I1 + I1, I2 + 1_2, I8*2, IA + I8, I1 - I2
      PRINT *, A*B, A/3, A + D, IA*0.5, D**2, A**IA, 2**M
      PRINT *, Z*Z, Z + 1, W*Z, CONJG(W), Z/(0.0,1.0)
      PRINT *, -A, +IA, (A), -(IA + 1)
      PRINT *, A .GT. 2, IA .EQ. IB, Z .EQ. (1.0,2.0), C .LT. E
      PRINT *, L .AND. L1, L .OR. .FALSE., .NOT. L, L .EQV. L1
      PRINT *, C // '!', C // E, 'x' // C // E(1)
      PRINT *, ABS(A - 2.5), SQRT(A), SIN(D), EXP(-A), MOD(IA, 3)
      PRINT *, MAX(IA, IB), MIN(A, B, 2.5), MERGE(IA, IB, L), SIGN(A, B)
      PRINT *, REAL(IA), INT(B), NINT(B*1.3), DBLE(A), CMPLX(A, B)
      PRINT *, IAND(IA, 3), IOR(IA, IB), ISHFT(IA, 2), BTEST(IA, 0)
      PRINT *, ICHAR(CHAR(IA + 66)), LEN_TRIM(C), INDEX(E, 'b')
      PRINT *, ADJUSTR(C) // '|', MAX(C, E), MERGE(C, E, LGT(C, E))
      PRINT *, INT(A*3, 8), AIMAG(Z), REAL(W), ABS(Z)
      LM = M .GT. N
      PRINT *, LM
C     scalars have one value for all elements, also of functions
      PRINT *, A*F(2.0) + F(A(2)), CALLS
      COUNTS = 0
      PRINT *, G(1) // 'x' // C
      PRINT *, C // (G(1) // 'x') // C // G(2), COUNTS
      PRINT *, IA + 2*ICHAR(G(1)) - ICHAR(G(2)), COUNTS
      PRINT *, (IA + K, K = 1, 2), (M*K, K = 2, 3)
      PRINT '(4F8.3)', A/7, B*B
      WRITE (LINE, '(4I5)') IA*IB
      PRINT *, LINE
      WRITE (LINE, *) C // '.'
      PRINT *, LINE
      OPEN (9, STATUS='SCRATCH', FORM='UNFORMATTED')
      WRITE (9) A*2, IA + 1
      REWIND 9
      READ (9) B, IB
      PRINT *, B, IB
      X = 2
      CALL SHAPES(A, M, 4, 2, X)
      CALL SHAPES(A, M, 2, 3, X)
      PRINT *, SIZE(M + 1), SIZE(M + 1, 2), SIZEOF(D*2), LEN(C // 'xy')
      K = 2
      PRINT *, LBOUND(B + 1, 1), UBOUND(B + 1, 1), LBOUND(-N, K)
      PRINT *, UBOUND(N*2, 1), UBOUND((N), K), LBOUND((B), K - 1)
      END

C     which reference it was: A, B, ...
      CHARACTER*1 FUNCTION G(I)
      INTEGER I, COUNTS
      COMMON /LETTER/ COUNTS
      G = CHAR(ICHAR('A') + COUNTS)
      COUNTS = COUNTS + 1
      END

C     adjustable arrays, COMMON, and CHARACTER*(*)
      SUBROUTINE SHAPES(A, M, N, K, X)
      INTEGER N, K, M(K, 0:1)
      REAL A(N), X, T(4)
      COMMON /ALL/ T, CALLS
      INTEGER CALLS
      CHARACTER*3 C(3)
      COMMON /CHR/ C
      PRINT *, A*X, M*2, T + 1
      CALL TEXTS(C, C(2)(1:2), 3)
      END

      SUBROUTINE TEXTS(C, S, N)
      INTEGER N
      CHARACTER*(*) C(N), S
      PRINT *, C // S // '/', LEN(C), C .EQ. S
      END

      REAL FUNCTION F(X)
      REAL X, A(4)
      INTEGER CALLS
      COMMON /ALL/ A, CALLS
      CALLS = CALLS + 1
      F = X
      END
