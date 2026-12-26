C     Keywords for the arguments of intrinsic functions, in any order.
      IMPLICIT INTEGER (A-W)
      INTEGER V(3)
      REAL X, Y, Z
      CHARACTER*8 T
      DOUBLE PRECISION D
      PARAMETER (K = MOD(P=5, A=17), M = ISHFT(SHIFT=3, I=1))
      G(I) = MOD(P=I, A=20)
      DATA V /7, 8, 9/
      T = 'ABCABC'
      X = 2.5
      Y = -4.0
      D = 0.5D0
      PRINT *, K, M, G(6), IAND(J=12, I=10), IEOR(5, J=1)
      PRINT *, SIGN(B=Y, A=X), ATAN2(X=X, Y=Y), DIM(Y=Y, X=X)
      PRINT *, INDEX(SUBSTRING='BC', STRING=T), INDEX('ABCABC', 'BC',
     1         BACK=.TRUE.), INDEX(BACK=.TRUE., STRING=T, SUBSTRING='A')
      PRINT *, SCAN(T, SET='CB'),
     1         VERIFY(SET='AB', STRING=T, BACK=.TRUE.)
      PRINT *, ISHFTC(SIZE=4, I=9, SHIFT=1), ISHFTC(I=9, SHIFT=2)
      PRINT *, IBITS(LEN=3, I=77, POS=2), BTEST(POS=0, I=5)
      PRINT *, REAL(A=3), CMPLX(Y=Y, X=X), CMPLX(X, KIND=8, Y=1)
      PRINT *, MERGE(MASK=X .GT. Y, FSOURCE=1, TSOURCE=2)
      PRINT *, MAX(1, A3=3, A2=2), MIN(A2=4, A1=9), AMAX1(A2=Y, A1=X)
      PRINT *, LGE(STRING_B='A', STRING_A='B'), LEN(STRING=T)
      PRINT *, REPEAT(NCOPIES=2, STRING='AB'), TRIM(STRING=T) // '|'
      PRINT *, SELECTED_REAL_KIND(R=100), SELECTED_REAL_KIND(P=3, R=5)
      PRINT *, DSIN(X=D), BESSEL_JN(X=1.0, N=2), HYPOT(Y=3.0, X=4.0)
      PRINT *, DSHIFTL(SHIFT=4, J=0, I=3), MERGE_BITS(MASK=6, J=1, I=7)
      PRINT *, MOD(P=4, A=V), MAX(A2=V, A1=8), SUM(MOD(P=2, A=V))
      PRINT *, OUT_OF_RANGE(MOLD=1_1, X=300), NINT(KIND=8, A=2.5)
      PRINT *, CHAR(I=65), ICHAR(C='B'), LEN_TRIM(STRING='AB  ')
C     the arguments of MAX are evaluated in the order written
      PRINT *, MAX(A2=NEXT(1), A1=NEXT(10))
      END

      INTEGER FUNCTION NEXT(I)
      SAVE N
      DATA N /0/
      N = N + I
      NEXT = N
      END
