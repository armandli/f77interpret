C     Gaussian elimination with partial pivoting and iterative
C     improvement: COMMON, adjustable arrays, dummy procedures
      PROGRAM SOLVE
      PARAMETER (NMAX=8)
      REAL*8 A(NMAX,NMAX),B(NMAX),X(NMAX)
      INTEGER N
      COMMON /SYSTEM/ N,A,B,X
      COMMON /STATS/ NSWAP,DET
      REAL*8 DET,ERR
      EXTERNAL HILB,TRIDI,MYMAX
      REAL*8 HILB,TRIDI,MYMAX
      INTRINSIC DABS
      DO 10 N=2,NMAX,3
        CALL RUN(TRIDI,DABS,MYMAX,'TRIDIAGONAL')
   10 CONTINUE
      N=4
      CALL RUN(HILB,DABS,MYMAX,'HILBERT')
      ERR=0
      DO 20 I=1,N
   20 ERR=DMAX1(ERR,DABS(X(I)-I))
      IF (ERR.GT.1D-9) STOP 1
      END
      SUBROUTINE RUN(F,ABSF,BIGGER,NAME)
      PARAMETER (NMAX=8)
      REAL*8 A,B,X,F,ABSF,BIGGER,DET,W(NMAX,NMAX),R,RESID
      COMMON /SYSTEM/ N,A(NMAX,NMAX),B(NMAX),X(NMAX)
      COMMON /STATS/ NSWAP,DET
      CHARACTER*(*) NAME
      INTEGER IP(NMAX)
      EXTERNAL F,ABSF,BIGGER
      DO 20 I=1,N
        B(I)=0
        DO 10 J=1,N
          A(I,J)=F(I,J)
          W(I,J)=A(I,J)
          B(I)=B(I)+A(I,J)*DBLE(J)
   10   CONTINUE
        X(I)=B(I)
   20 CONTINUE
      CALL FACTOR(W,NMAX,N,IP,ABSF,IBAD)
      IF (IBAD.NE.0) GO TO 99
      CALL BACK(W,NMAX,N,IP,X)
      RESID=0
      DO 40 I=1,N
        R=B(I)
        DO 30 J=1,N
   30   R=R-A(I,J)*X(J)
        RESID=BIGGER(RESID,ABSF(R))
   40 CONTINUE
      PRINT*,NAME,LEN(NAME),N,NSWAP,NINT(1D3*DET),RESID.LT.1D-12
      PRINT*,(NINT(1D6*X(I)),I=1,N)
      RETURN
   99 PRINT*,NAME,' IS SINGULAR'
      END
      SUBROUTINE BACK(A,LD,N,IP,X)
      REAL*8 A(LD,*),X(N),T
      INTEGER IP(N)
      DO 20 K=1,N-1
        T=X(IP(K))
        X(IP(K))=X(K)
        X(K)=T
        DO 10 I=K+1,N
   10   X(I)=X(I)-A(I,K)*T
   20 CONTINUE
      DO 40 K=N,1,-1
        X(K)=X(K)/A(K,K)
        DO 30 I=1,K-1
   30   X(I)=X(I)-A(I,K)*X(K)
   40 CONTINUE
      END
      SUBROUTINE FACTOR(A,LD,N,IP,ABSF,IBAD)
      REAL*8 A(LD,N),ABSF,T,DET
      INTEGER IP(*)
      COMMON /STATS/ NSWAP,DET
      IBAD=0
      NSWAP=0
      DET=1
      DO 50 K=1,N
        M=K
        DO 10 I=K+1,N
   10   IF (ABSF(A(I,K)).GT.ABSF(A(M,K))) M=I
        IP(K)=M
        IF (A(M,K).EQ.0) THEN
          IBAD=1
          RETURN
        END IF
        IF (M.NE.K) THEN
          NSWAP=NSWAP+1
          DET=-DET
          DO 20 J=K,N
            T=A(M,J)
            A(M,J)=A(K,J)
   20     A(K,J)=T
        END IF
        DET=DET*A(K,K)
        DO 40 I=K+1,N
          A(I,K)=A(I,K)/A(K,K)
          DO 30 J=K+1,N
   30     A(I,J)=A(I,J)-A(I,K)*A(K,J)
   40   CONTINUE
   50 CONTINUE
      END
      REAL*8 FUNCTION HILB(I,J)
      HILB=1D0/DBLE(I+J-1)
      END
      REAL*8 FUNCTION TRIDI(I,J)
      TRIDI=MERGE(1D0,DIM(1D0,DBLE(IABS(I-J)-1)),I.EQ.J)*
     & SIGN(1+IABS(I-J),J-I)
      END
      REAL*8 FUNCTION MYMAX(X,Y)
      REAL*8 X,Y
      MYMAX=DMAX1(X,Y)
      END
