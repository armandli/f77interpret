C     Reductions of array expressions, with DIM and MASK (ADR-059).
      PROGRAM ARRRED
      INTEGER IA(4), IB(4), M(2,3), IZ(0), K, CALLS
      INTEGER*1 I1(3)
      REAL A(4), R(4), X, Q(3), G
      REAL*8 D(3), DZ(0)
      COMPLEX Z(2)
      COMPLEX*16 W(2)
      LOGICAL L(4), LM(2,3), LZ(0)
      CHARACTER*2 C(5), CZ(0)
      COMMON /CNT/ CALLS
      DATA IA /3, 1, 4, 1/, IB /5, 9, 2, 6/, M /1, 2, 3, 4, 5, 6/
      DATA I1 /100, 27, 1/, A /1., 2., 3., 4./, D /3D200,4D200,0D0/
      DATA Z /(1.0,2.0), (0.0,-1.0)/, W /(1D0,1D0), (2D0,0D0)/
      DATA L /.TRUE., .FALSE., .TRUE., .TRUE./
      DATA C /'b', 'a', 'c', 'a', 'c'/, Q /1E-30, 3E-30, 4E-30/
      CALLS = 0
      X = 0
      LM = M .GT. 2
      PRINT *, SUM(IA + IB), SUM(A*A), PRODUCT(A + 1), SUM(M*2), SUM(I1)
      PRINT *, MAXVAL(-IA), MINVAL(A*IB), MAXVAL(M - 3), SUM(Z*W)
      PRINT *, COUNT(IA .GT. 1), ANY(A .GT. 3), ALL(A .GT. 3), COUNT(LM)
      PRINT *, SUM(IA, 1), SUM(IA, DIM=1), SUM(IA, L), SUM(IA, 1, L)
      PRINT *, SUM(IA, MASK=IA .GT. 1), SUM(ARRAY=IA, MASK=L, DIM=1)
      PRINT *, SUM(M, M .NE. 3), SUM(M, LM), SUM(IA, .FALSE.)
      PRINT *, PRODUCT(IB, .NOT. L), MAXVAL(IA + IB, MASK=L)
      PRINT *, MINVAL(A, A .GT. 9), MAXVAL(IA, IA .GT. 9)
      PRINT *, IALL(IB), IANY(IA), IPARITY(IA), IALL(IA + 1, L)
      PRINT *, IANY(IA, 1, L), IPARITY(IA, MASK=IA .EQ. 1), IALL(IZ)
      PRINT *, PARITY(L), PARITY(L, 1), PARITY(LZ), PARITY(IA .GT. 1)
      PRINT *, NORM2(A), NORM2(D), NORM2(Q), NORM2(X=A - 1), NORM2(DZ)
      PRINT *, SUM(IZ), PRODUCT(DZ), MAXVAL(DZ), MINVAL(IZ), ANY(LZ)
      PRINT *, MAXVAL(C), MINVAL(C), MAXVAL(C//'x'), MINVAL(C,C.GT.'a')
      PRINT *, ICHAR(MAXVAL(CZ)), ICHAR(MINVAL(CZ))
C     places
      PRINT *, MAXLOC(IA, 1), MINLOC(IA, 1), MINLOC(IA, 1, BACK=.TRUE.)
      PRINT *, MAXLOC(IA, 1, IA .LT. 4), MAXLOC(IA + IB, DIM=1, MASK=L)
      PRINT *, MINLOC(IA,1,IA.GT.9), MAXLOC(IZ,1), MAXLOC(IA,1,X.GT.1)
      PRINT *, MAXLOC(IA, 1, L, 8, .TRUE.), MINLOC(A*(-1), 1, KIND=2)
      PRINT *, MAXLOC(C, 1), MAXLOC(C, 1, BACK=.TRUE.), MINLOC(C, 1)
      PRINT *, MINLOC(C // 'z', 1, C .NE. 'a')
      R = 0
      R(2) = 5
      R(1) = X/X
      R(4) = R(1)
      PRINT *, MAXVAL(R), MAXLOC(R, 1), MINLOC(R, 1, R .GT. 1)
      PRINT *, MAXLOC(R, 1, R .NE. R), MINLOC(R + X/X, 1)
      PRINT *, FINDLOC(IA, 1, 1), FINDLOC(IA, 1, 1, BACK=.TRUE.)
      PRINT *, FINDLOC(IA, 7, 1), FINDLOC(IA, 1.0, DIM=1, MASK=.NOT. L)
      PRINT *, FINDLOC(IA, VALUE=1, DIM=1, MASK=L), FINDLOC(L,.FALSE.,1)
      PRINT *, FINDLOC(C, 'c   ', 1), FINDLOC(C // 'y', 'a y', 1)
      PRINT *, FINDLOC(Z, (0.0,-1.0), 1), FINDLOC(A/2, 1.5, 1, KIND=8)
C     two arrays
      PRINT *, DOT_PRODUCT(IA,A), DOT_PRODUCT(Z,W)
      PRINT *, DOT_PRODUCT(D,D/4D200)
      PRINT *, DOT_PRODUCT(L, IA .EQ. 1), DOT_PRODUCT(IA + 1, IB - 1)
      PRINT *, DOT_PRODUCT(VECTOR_A=A, VECTOR_B=A), IS_CONTIGUOUS(A)
C     within others, and with functions
      A = A/SUM(A)
      PRINT *, A, SUM(A*SUM(IA*A)), MAXVAL(A + MINVAL(A))
      PRINT *, SUM(IA*INT(G(2.0)), A .LT. G(3.0)), CALLS
      PRINT *, SUM(IA*INT(G(2.0)), G(3.0) .GT. 4), CALLS
      K = 1
      PRINT *, SUM(IA, K), COUNT(L, 1, 8)
      IF (ANY(IA .EQ. 4)) PRINT *, 'has 4'
      CALL SUMS(IA + IB, 4)
      CALL SUMS((IA), 4)
      PRINT *, IA
      CALL TEXTS(C, 5, .FALSE.)
      CALL TEXTS(C, 5, .TRUE.)
      CALL TEXTS(C, 0, .TRUE.)
      END

C     texts with a length from the call keep it if there are no elements
      SUBROUTINE TEXTS(D, N, Q)
      INTEGER N, CALLS
      CHARACTER*(*) D(N)
      CHARACTER*9 E
      LOGICAL Q
      COMMON /CNT/ CALLS
      REAL G
      CALLS = 0
      PRINT '(3A)', '[', MAXVAL(D, MASK=Q), ']'
      PRINT *, LEN(MINVAL(D, Q)), MAXVAL(D, Q) .EQ. '  '
      E = MINVAL(D // 'ab', N .EQ. 4) // 'end'
      PRINT *, E, ICHAR(MAXVAL(D, .FALSE.)), LEN(MAXVAL(D // D))
      E = MAXVAL(D // 'ab', Q .AND. D .NE. 'c') // 'end'
      PRINT *, E, LEN(MINVAL(D // D, D .EQ. 'z'))
C     the length needs the value of the function, a number does not
      E = MAXVAL(D // CHAR(INT(G(65.0))), Q) // 'end'
      PRINT *, E, CALLS
      PRINT *, SUM(ICHAR(D) + INT(G(1.0)), Q), CALLS
      PRINT *, MAXLOC(D // CHAR(INT(G(65.0))), 1, Q), CALLS
      PRINT *, FINDLOC(D // CHAR(INT(G(65.0))), 'c A', 1, Q), CALLS
      PRINT *, MINLOC(ICHAR(D) + INT(G(1.0)), 1, MASK=Q), CALLS
      END

C     an expression as an actual argument is a copy
      SUBROUTINE SUMS(K, N)
      INTEGER N, K(N), H(2:3, 2)
      F(X) = SUM(K*X) + MAXVAL(K)
      PRINT *, K, F(2.0), F(F(1.0))
      K = 0
      H = 3
      PRINT *, SUM(H, MASK=H .EQ. 3), K
      END

      REAL FUNCTION G(X)
      REAL X
      INTEGER CALLS
      COMMON /CNT/ CALLS
      CALLS = CALLS + 1
      G = X
      END
