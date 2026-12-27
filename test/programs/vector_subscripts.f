      PROGRAM VECSUB
C     vector subscripts as values
      INTEGER A(5), B(5), IS(2), IB(3), M(3,4), NP(2), MP(2,2), N, NF
      INTEGER SF, G, Q(4), QT(3,2), I, K, Z(-1:2)
      INTEGER*1 I1(2)
      INTEGER*8 I8(2)
      REAL X(5), RS(2)
      REAL*8 E(2,2,2)
      COMPLEX W(3)
      LOGICAL L(3)
      CHARACTER*4 C(3), FMT(2), S(2)
      EXTERNAL NF, G
      PARAMETER (NP=[3,1], MP=RESHAPE([1,2,3,4],[2,2]))
      PARAMETER (N=SIZE(M(NP,:)), S=['abcd','efgh'])
      INTEGER NR(2), NV(SUM(NP([1,1,2])))
      PARAMETER (NR=NP([2,1]))
      SF(I) = SUM(A(IS)) + I
      DATA A /10,20,30,40,50/, B /1,2,3,4,5/, IS /2,3/, IB /3,1,2/
      DATA M /11,21,31,12,22,32,13,23,33,14,24,34/
      DATA I1 /2,4/, I8 /5,1/, X /1.5,2.5,3.5,4.5,5.5/, RS /2.9,1.1/
      DATA E /1,2,3,4,5,6,7,8/, W /(1,2),(3,4),(5,6)/
      DATA L /.TRUE.,.FALSE.,.TRUE./, C /'abcd','efgh','ijkl'/
      DATA Q([3,1]) /1,2/, QT([1,3],[2,1]) /1,2,3,4/, QT(2,:) /8,9/
      DATA FMT /'I4)','(1X,'/, Z /1,2,3,4/
C     every kind of subscript
      PRINT *, A(IS), A(IS+1), A(IB), A((IS))
      PRINT *, A(I1), A(I8), A(RS), A(IS*1D0), A([1_8,2_8])
      PRINT *, A(PACK(IS,IS.GT.2)), A(MAXLOC(A)), B(MINLOC(ABS(A-31)))
      PRINT *, A(CSHIFT(IS,1)), A(MERGE(IS,NP,L(:2))), A(SHAPE(M))
      PRINT *, A(IB(3:1:-1)), A(IB(IB)), A(IB(IB(IB))), A(IS(IS-1))
      PRINT *, A(MAXLOC(A,1)), A(SUM(IS)-1), A(MAXLOC(M,1))
      PRINT *, A([1,1,2,1]), A([(I,I=1,5,2)]), Z([-1,2])
C     more than one dimension
      PRINT *, M(IS,IB)
      PRINT *, M(3:1:-1,IS)
      PRINT *, M(IS,3:1:-1)
      PRINT *, M(2,IS), M(IS,2), M(IB(3:1:-2),2)
      PRINT *, E([2,1],1,[2,1]), E(1,[2,1],:), E([1],[1],[2])
C     other types
      PRINT *, X(IS), W(IB), L(IB), C(IB)
      PRINT *, C(IS)(2:3), C(IB)(IS(1):IS(2)), C(IS)(3:2), '|'
C     in expressions, functions and constructors
      PRINT *, A(IS)*2 + B(IS), -A(IS), A(IS) .EQ. [20,31]
      PRINT *, SQRT(X(IS)), MOD(A(IB),7), MAX(A(IS),25)
      PRINT *, C(IS)//'x', LEN_TRIM(C(IS)), INDEX(C(IS),'g')
      PRINT *, SUM(A(IS)), MAXVAL(A(IB)), COUNT(L([1,3])), ALL(L([1,3]))
      PRINT *, SUM(M(IS,IB),1), SUM(M(IS,IB),2)
      PRINT *, SUM(M(IS,IB), MASK=M(IS,IB).GT.22), MAXLOC(A(IB))
      PRINT *, DOT_PRODUCT(A(IS),B(IS)), MATMUL(M(IS,:),B([1,2,1,2]))
      PRINT *, TRANSPOSE(M(IS,IB)), CSHIFT(A(IB),1)
      PRINT *, RESHAPE(A(IB),[2,2],A(IS)), TRANSFER(A(IS),[1_2])
      PRINT *, [A(IS),B(IS)], [(A(IB(1:I)),I=1,3)]
C     nothing but the shape
      PRINT *, N, SHAPE(M(IB,:)), SIZE(M(IB,:),2), SIZE(M(NP,IS))
      PRINT *, SIZEOF(A(IS)), RANK(M(IS,IB)), RANK(M(1,IS)), KIND(A(IS))
      PRINT *, LBOUND(A(IS)), UBOUND(M(IB,IS)), LEN(C(IS)(2:3))
      PRINT *, IS_CONTIGUOUS(A(IS)), SIZE(A([NF(2),NF(3)]))
C     without elements
      PRINT *, SIZE(A(PACK(IS,.FALSE.))), SUM(A(IS(2:1))), M([9],2:1)
C     constants
      PRINT *, SIZEOF(A(IS)), RANK(M(IS,IB)), RANK(M(1,IS))
      PRINT *, S([2,1]), S([2,1])(2:3), NP(NP(2:2)), A(NP+1)
      PRINT *, Q, QT
C     evaluated once, in the order of the dimensions
      K = SUM(M([NF(1),NF(2)],NF(3)))
      PRINT *, K
C     output, formats, implied DO
      WRITE (*,'(3I4)') A(IB)
      WRITE (*,'(2(A,1X))') C(IS)(2:2)
      WRITE (*,FMT([2,1])) 42
      PRINT *, (M(IS,I), M(I,IS), A(IB(I:3)), I=1,3)
C     arguments are copies
      CALL SHOW(A(IS), 2)
      CALL SHOW(M(IS,IB), 6)
      CALL SHOW(NP([2,1]), 2)
      CALL TEXTS(C(IB), 3)
      CALL DUMMY(A, M, IB, 3)
      PRINT *, A, M, C
      PRINT *, SF(IS(1)), G(IS), G(A(IS))
C     read again whenever they are used
      DO 10 I = 1, 2
        IS = IS + 1
        PRINT *, A(IS)
   10 CONTINUE
      END
      INTEGER FUNCTION NF(I)
      PRINT *, 'NF', I
      NF = I
      END
      INTEGER FUNCTION G(J)
      INTEGER J(2)
      G = J(1) + 10*J(2)
      END
      SUBROUTINE SHOW(J, N)
      INTEGER J(N)
      PRINT *, 'SHOW', J
      J(1) = -1
      END
      SUBROUTINE TEXTS(T, N)
      CHARACTER*(*) T(N)
      INTEGER J(2)
      J = [N,1]
      PRINT *, LEN(T), T, T(J)(LEN(T):)
      T = '?'
      END
      SUBROUTINE DUMMY(J, K, L, N)
      INTEGER J(0:*), K(N,*), L(N)
      PRINT *, J(L-1), K(L,2:3), K(2,L), SIZE(K(L,L))
      END
