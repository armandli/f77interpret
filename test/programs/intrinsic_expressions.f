C     statement functions, DATA, parameters, bounds
      PARAMETER (PI=3.14159265,N=INT(ABS(-3.7)),M=MAX(2,N,1),R=2.**.5)
      PARAMETER (K=ICHAR('A'),L=MOD(17,5),IB=IAND(12,10),S=SQRT(2.))
      REAL*8 DP
      PARAMETER (DP=DBLE(1)/3,NN=NINT(2.5),IS=ISIGN(3,-1))
      DIMENSION A(MAX(N,M),MOD(7,4)),IV(IABS(-6))
      CHARACTER*(L+1) C
      CHARACTER*(*) T
      PARAMETER (T='HELLO')
      CHARACTER*(LEN(T)) U
      INTEGER IW(LEN(T))
      F(X)=SQRT(X*X+1)+MAX(X,2.,3.)
      G(X)=F(SIN(X))+F(COS(X))
      I(J)=MOD(ABS(J),7)
      DATA IV(MAX(1,2)),IV(IABS(-3))/7,8/,(IV(J+MAX(0,0)),J=4,6)/3*9/
      DATA IV(1)/5/,IW/5*2/,B/3.5/
      U='ABCDEFG'
      C=U
      PRINT*,N,M,R,K,L,IB,S,DP,NN,IS,U,C,IV,SUM(IW),SIZE(A)
      PRINT*,F(2.),NINT(1E4*G(.5)),I(-20),I(I(-19)+20),F(REAL(I(9)))
      A(MOD(7,4),MIN(2,5))=EXP(1.)
      PRINT*,A(3,2),A(INT(B),MAX(1,2))
      DO 10 J=MIN(1,2),MAX(3,INT(B)),ABS(-1)
      IF(MOD(J,2).EQ.0) GOTO 10
      PRINT*,J,NINT(100*SIN(J*PI/4)**2),(-1)**J,REAL(J)/MAX(J,2)
   10 CONTINUE
      GOTO (20,30),MOD(5,3)
   20 PRINT*,'NO'
   30 IF(ABS(SIN(PI))-.1) 40,50,50
   40 PRINT*,U(MAX(1,2):MIN(3,INT(B))),U(LEN(U):)//CHAR(33)
   50 X=EXP(B*30)
      Y=EXP(-B*30)
      Z=SQRT(-B)
      END
